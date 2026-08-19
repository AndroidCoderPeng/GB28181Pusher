//
// Created by pengx on 2026/08/18.
//

#include "transaction_manager.hpp"

#include <chrono>
#include <osipparser2/osip_parser.h>
#include <random>

#include "src/logger.hpp"
#include "transport.hpp"
#include "message_wrapper.hpp"

#define LOG_TAG "JNI-TransactionManager"

TransactionManager::TransactionManager(Transport *transport) : _transport(transport) {
    Logger::tag(LOG_TAG).i("TransactionManager created");
}

// ===================== 事务创建 =====================

int TransactionManager::createTransaction(TxMethod method,
                                          const std::string &call_id,
                                          int cseq,
                                          bool allocate_dialog) {
    std::lock_guard<std::mutex> lock(_mutex);

    const int tid = _tid_seed.fetch_add(1);

    Transaction transaction;
    transaction.tid = tid;
    transaction.cid = _cid_seed.fetch_add(1);
    transaction.method = method;
    transaction.branch = generate_branch();
    transaction.call_id = call_id.empty() ? generate_call_id("gb28181") : call_id;
    transaction.cseq = cseq > 0 ? cseq : 1;
    transaction.state = TxState::INIT;

    if (allocate_dialog) {
        transaction.did = _did_seed.fetch_add(1);
        _dialog_to_tid[transaction.did] = tid;
    }

    _txs.emplace(tid, std::move(transaction));
    return tid;
}

int TransactionManager::newOutgoing(TxMethod method, const std::string &callId, int cseq) {
    return createTransaction(method, callId, cseq, false);
}

int TransactionManager::newCall(const std::string &callId) {
    return createTransaction(TxMethod::INVITE, callId, 1, true);
}

// ===================== 查询 / 匹配 =====================

bool TransactionManager::find(int tid, Transaction &out) {
    std::lock_guard<std::mutex> lock(_mutex);

    auto it = _txs.find(tid);
    if (it == _txs.end()) {
        return false;
    }

    out = it->second;
    return true;
}

bool TransactionManager::findByCallId(const std::string &callId, Transaction &out) {
    std::lock_guard<std::mutex> lock(_mutex);
    for (auto &kv : _txs) {
        if (kv.second.call_id == callId) {
            out = kv.second;
            return true;
        }
    }
    return false;
}

bool TransactionManager::findByDialog(int did, Transaction &out) {
    std::lock_guard<std::mutex> lock(_mutex);
    auto it = _dialog_to_tid.find(did);
    if (it == _dialog_to_tid.end()) {
        return false;
    }
    auto tx_it = _txs.find(it->second);
    if (tx_it == _txs.end()) {
        return false;
    }
    out = tx_it->second;
    return true;
}

bool TransactionManager::matchIncoming(osip_message_t *msg, Transaction &out) {
    if (!msg) {
        return false;
    }

    osip_via_t *via = nullptr;
    osip_message_get_via(msg, 0, &via);

    std::string incoming_branch;

    if (via && osip_via_get_branch(via, incoming_branch)) {
        std::lock_guard<std::mutex> lock(_mutex);

        for (const auto &item : _txs) {
            if (item.second.branch == incoming_branch) {
                out = item.second;
                return true;
            }
        }

        return false;
    }

    const std::string call_id = osip_msg_get_call_id(msg);
    const std::string method = osip_msg_get_cseq_method(msg);
    const int cseq = osip_msg_get_cseq_number(msg);

    std::lock_guard<std::mutex> lock(_mutex);

    for (const auto &item : _txs) {
        const Transaction &transaction = item.second;

        if (transaction.call_id == call_id &&
                transaction.cseq == cseq &&
                tx_method_name(transaction.method) == method) {
            out = transaction;
            return true;
        }
    }

    return false;
}

// ===================== 终止 =====================

void TransactionManager::terminate(int tid) {
    std::lock_guard<std::mutex> lock(_mutex);
    auto it = _txs.find(tid);
    if (it == _txs.end()) {
        return;
    }
    int did = it->second.did;
    _txs.erase(it);
    if (did > 0) {
        _dialog_to_tid.erase(did);
    }
    Logger::tag(LOG_TAG).d_fmt("事务已终止 tid=%d", tid);
}

void TransactionManager::terminateByDialog(int did) {
    std::lock_guard<std::mutex> lock(_mutex);
    auto dit = _dialog_to_tid.find(did);
    if (dit == _dialog_to_tid.end()) {
        return;
    }
    _txs.erase(dit->second);
    _dialog_to_tid.erase(dit);
    Logger::tag(LOG_TAG).d_fmt("对话已终止 did=%d", did);
}

// ===================== 发送 =====================

bool TransactionManager::sendRequest(osip_message_t *msg, int tid) {
    if (!msg || !_transport) {
        return false;
    }

    char *buf = nullptr;
    size_t len = 0;
    if (osip_message_to_str(msg, &buf, &len) != 0 || !buf) {
        Logger::tag(LOG_TAG).e("序列化请求失败");
        return false;
    }
    std::string raw(buf, len);
    osip_free(buf)

    bool ok = _transport->send(raw);
    if (ok) {
        std::lock_guard<std::mutex> lock(_mutex);
        auto it = _txs.find(tid);
        if (it != _txs.end()) {
            it->second.state = TxState::SENT;
        }
    } else {
        Logger::tag(LOG_TAG).e_fmt("发送请求失败 tid=%d", tid);
    }
    return ok;
}

bool TransactionManager::sendResponse(osip_message_t *msg, int tid) {
    if (!msg || !_transport) {
        return false;
    }

    char *buf = nullptr;
    size_t len = 0;
    if (osip_message_to_str(msg, &buf, &len) != 0 || !buf) {
        Logger::tag(LOG_TAG).e("序列化响应失败");
        return false;
    }
    std::string raw(buf, len);
    osip_free(buf)

    bool ok = _transport->send(raw);
    if (!ok) {
        Logger::tag(LOG_TAG).e_fmt("发送响应失败 tid=%d", tid);
    }
    return ok;
}

// ===================== 工具 =====================

std::string TransactionManager::generate_branch() {
    // RFC3261: branch 必须以 "z9hG4bK" 开头
    static std::mt19937_64 rng(std::chrono::steady_clock::now().time_since_epoch().count());
    std::uniform_int_distribution<uint64_t> dist(0, UINT64_MAX);
    char buf[32];
    snprintf(buf, sizeof(buf), "z9hG4bK%016llx", static_cast<unsigned long long>(dist(rng)));
    return buf;
}

std::string TransactionManager::generate_call_id(const std::string &host) {
    static std::mt19937_64 rng(std::chrono::steady_clock::now().time_since_epoch().count());
    std::uniform_int_distribution<uint64_t> dist(0, UINT64_MAX);
    char buf[48];
    snprintf(buf,
             sizeof(buf),
             "%016llx@%s",
             static_cast<unsigned long long>(dist(rng)),
             host.c_str());
    return buf;
}

const char *TransactionManager::tx_method_name(TxMethod m) {
    switch (m) {
        case TxMethod::REGISTER:
            return "REGISTER";
        case TxMethod::MESSAGE:
            return "MESSAGE";
        case TxMethod::INVITE:
            return "INVITE";
        case TxMethod::BYE:
            return "BYE";
        case TxMethod::ACK:
            return "ACK";
        case TxMethod::SUBSCRIBE:
            return "SUBSCRIBE";
        default:
            return "UNKNOWN";
    }
}