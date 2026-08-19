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

Transaction *TransactionManager::createTransaction(TxMethod method) {
    std::lock_guard<std::mutex> lock(_mutex);
    int tid = _tid_seed.fetch_add(1);
    Transaction tx;
    tx.tid = tid;
    tx.method = method;
    tx.branch = generate_branch();
    tx.call_id = generate_call_id("gb28181");
    tx.cseq = 1;
    tx.state = TxState::INIT;
    auto it = _txs.emplace(tid, std::move(tx)).first;
    return &(it->second);
}

int TransactionManager::newOutgoing(TxMethod method, const std::string &callId, int cseq) {
    Transaction *tx = createTransaction(method);
    if (!callId.empty()) {
        tx->call_id = callId;
    }
    if (cseq > 0) {
        tx->cseq = cseq;
    }
    tx->cid = _cid_seed.fetch_add(1);
    Logger::tag(LOG_TAG).d_fmt("新建出向事务 tid=%d cid=%d method=%d",
                               tx->tid,
                               tx->cid,
                               static_cast<int>(method));
    return tx->tid;
}

int TransactionManager::newCall(const std::string &callId) {
    Transaction *tx = createTransaction(TxMethod::INVITE);
    if (!callId.empty()) {
        tx->call_id = callId;
    }
    tx->cid = _cid_seed.fetch_add(1);
    tx->did = _did_seed.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _dialog_to_tid[tx->did] = tx->tid;
    }
    Logger::tag(LOG_TAG).d_fmt("新建呼叫事务 tid=%d cid=%d did=%d", tx->tid, tx->cid, tx->did);
    return tx->tid;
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

Transaction *TransactionManager::matchIncoming(osip_message_t *msg) {
    if (!msg) {
        return nullptr;
    }

    // 1) 响应：按 Via branch 匹配我们发出的事务
    osip_via_t *via = nullptr;
    osip_message_get_via(msg, 0, &via);
    std::string in_branch;
    if (via && osip_via_get_branch(via, in_branch)) {
        std::lock_guard<std::mutex> lock(_mutex);
        for (auto &kv : _txs) {
            if (kv.second.branch == in_branch) {
                return &(kv.second);
            }
        }
        // 响应没匹配上任何已知 branch -> 可能是重传或乱序，返回 nullptr
        return nullptr;
    }

    // 2) 请求：按 Call-ID 找是否已有 dialog（注意：不能在此调用 findByCallId，否则与下方持锁冲突造成死锁，改为在锁内直接遍历）
    std::string cid_str = osip_msg_get_call_id(msg);
    if (!cid_str.empty()) {
        std::lock_guard<std::mutex> lock(_mutex);
        for (auto &kv : _txs) {
            if (kv.second.call_id == cid_str) {
                return &(kv.second);
            }
        }
    }
    return nullptr;  // 新事务（入站 INVITE / MESSAGE）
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