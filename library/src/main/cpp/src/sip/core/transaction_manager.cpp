//
// Created by pengx on 2026/08/18.
//

#include "transaction_manager.hpp"

#include <chrono>
#include <cstdio>
#include <random>

#include "message_wrapper.hpp"
#include "src/logger.hpp"
#include "transport.hpp"

#define LOG_TAG "JNI-TransactionManager"

TransactionManager::TransactionManager(Transport *transport) : _transport_ptr(transport) {
    Logger::tag(LOG_TAG).i("TransactionManager created");
}

int TransactionManager::create_transaction(TxMethod method,
                                           const std::string &call_id,
                                           int cseq,
                                           bool allocate_dialog) {
    std::lock_guard<std::mutex> lock(_mutex);

    const int tid = _tid_seed.fetch_add(1);

    Transaction transaction;
    transaction.tid = tid;
    transaction.cid = _cid_seed.fetch_add(1);
    transaction.method = method;
    transaction.state = TxState::INIT;
    transaction.branch = generate_branch();
    transaction.call_id = call_id.empty() ? generate_call_id("gb28181") : call_id;
    transaction.cseq = cseq > 0 ? cseq : 1;
    transaction.local_cseq = transaction.cseq;
    if (allocate_dialog) {
        transaction.did = _did_seed.fetch_add(1);
        _dialog_to_tid[transaction.did] = tid;
    }

    _txs.emplace(tid, std::move(transaction));
    return tid;
}

TxMethod TransactionManager::method_from_name(const std::string &method) {
    if (method == "REGISTER") {
        return TxMethod::REGISTER;
    }
    if (method == "MESSAGE") {
        return TxMethod::MESSAGE;
    }
    if (method == "INVITE") {
        return TxMethod::INVITE;
    }
    if (method == "BYE") {
        return TxMethod::BYE;
    }
    if (method == "ACK") {
        return TxMethod::ACK;
    }
    if (method == "SUBSCRIBE") {
        return TxMethod::SUBSCRIBE;
    }
    return TxMethod::OTHER;
}

int TransactionManager::new_outgoing(TxMethod method, const std::string &call_id, int cseq) {
    return create_transaction(method, call_id, cseq, false);
}

int TransactionManager::new_call(const std::string &call_id) {
    return create_transaction(TxMethod::INVITE, call_id, 1, true);
}

bool TransactionManager::find(int tid, Transaction &out) {
    std::lock_guard<std::mutex> lock(_mutex);
    auto iterator = _txs.find(tid);
    if (iterator == _txs.end()) {
        return false;
    }
    out = iterator->second;
    return true;
}

bool TransactionManager::find_by_call_id(const std::string &call_id, Transaction &out) {
    if (call_id.empty()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    for (const auto &item : _txs) {
        if (item.second.call_id == call_id) {
            out = item.second;
            return true;
        }
    }
    return false;
}

bool TransactionManager::find_by_dialog(int did, Transaction &out) {
    if (did <= 0) {
        return false;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    auto dialog_iterator = _dialog_to_tid.find(did);
    if (dialog_iterator == _dialog_to_tid.end()) {
        return false;
    }
    auto transaction_iterator = _txs.find(dialog_iterator->second);
    if (transaction_iterator == _txs.end()) {
        return false;
    }
    out = transaction_iterator->second;
    return true;
}

int TransactionManager::find_invite_by_call_id(const std::string &call_id, Transaction &out) {
    if (call_id.empty()) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    for (const auto &item : _txs) {
        const Transaction &transaction = item.second;
        if (transaction.call_id == call_id && transaction.method == TxMethod::INVITE) {
            out = transaction;
            return transaction.tid;
        }
    }
    return -1;
}

int TransactionManager::create_incoming(osip_message_t *message) {
    if (!message) {
        return -1;
    }

    const std::string call_id = osip_msg_get_call_id(message);
    const std::string method = osip_msg_get_cseq_method(message);
    const int cseq = osip_msg_get_cseq_number(message);
    if (call_id.empty() || method.empty() || cseq <= 0) {
        return -1;
    }

    const TxMethod tx_method = method_from_name(method);

    const std::string via = osip_msg_get_via(message);
    const std::string from = osip_msg_get_from(message);
    const std::string to = osip_msg_get_to(message);

    std::string branch;
    osip_via_t *via_header = nullptr;
    int ret = osip_message_get_via(message, 0, &via_header);
    if (ret == 0 && via_header) {
        osip_via_get_branch(via_header, branch);
    }

    std::string from_tag;
    std::string to_tag;
    osip_msg_get_from_tag(message, from_tag);
    osip_msg_get_to_tag(message, to_tag);

    std::lock_guard<std::mutex> lock(_mutex);

    // 防止同一个入站请求重复创建事务
    for (const auto &item : _txs) {
        const Transaction &existing = item.second;
        if (existing.call_id == call_id && existing.cseq == cseq && existing.method == tx_method) {
            return existing.tid;
        }
    }

    const int tid = _tid_seed.fetch_add(1);

    Transaction transaction;
    transaction.tid = tid;
    transaction.cid = _cid_seed.fetch_add(1);
    transaction.method = tx_method;
    transaction.state = TxState::PROCEEDING;
    transaction.branch = branch;
    transaction.call_id = call_id;
    transaction.cseq = cseq;
    transaction.remote_cseq = cseq;
    transaction.local_cseq = 1;
    transaction.via = via;
    transaction.from = from;
    transaction.to = to;
    transaction.from_tag = from_tag;
    transaction.to_tag = to_tag;

    if (tx_method == TxMethod::INVITE) {
        transaction.did = _did_seed.fetch_add(1);
        _dialog_to_tid[transaction.did] = tid;
    }

    _txs.emplace(tid, std::move(transaction));

    Logger::tag(LOG_TAG).d_fmt("创建入站事务 tid=%d method=%s call_id=%s",
                               tid,
                               method.c_str(),
                               call_id.c_str());
    return tid;
}

bool TransactionManager::match_incoming(osip_message_t *message, Transaction &out) {
    if (!message) {
        return false;
    }

    const int status_code = osip_message_get_status_code(message);

    osip_via_t *via = nullptr;
    if (osip_message_get_via(message, 0, &via) != 0) {
        via = nullptr;
    }

    std::string incoming_branch;
    if (via) {
        osip_via_get_branch(via, incoming_branch);
    }

    std::lock_guard<std::mutex> lock(_mutex);

    // SIP 响应优先按 Via branch 匹配出向事务。
    if (status_code > 0 && !incoming_branch.empty()) {
        for (const auto &item : _txs) {
            if (item.second.branch == incoming_branch) {
                out = item.second;
                return true;
            }
        }
        return false;
    }

    const std::string call_id = osip_msg_get_call_id(message);
    const std::string method = osip_msg_get_cseq_method(message);
    const int cseq = osip_msg_get_cseq_number(message);
    if (call_id.empty() || method.empty() || cseq <= 0) {
        return false;
    }

    const TxMethod tx_method = method_from_name(method);

    // 请求按 Call-ID、CSeq 和 Method 匹配。
    for (const auto &item : _txs) {
        const Transaction &transaction = item.second;
        if (transaction.call_id == call_id
                && transaction.cseq == cseq
                && transaction.method == tx_method) {
            out = transaction;
            return true;
        }
    }
    return false;
}

bool TransactionManager::update_to_tag(int tid, const std::string &to_tag) {
    if (tid <= 0 || to_tag.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(_mutex);
    auto iterator = _txs.find(tid);
    if (iterator == _txs.end()) {
        return false;
    }

    iterator->second.to_tag = to_tag;
    iterator->second.established = true;
    return true;
}

bool TransactionManager::update_from_response(int tid, osip_message_t *response) {
    if (tid <= 0 || !response) {
        return false;
    }

    std::string to_tag;
    osip_msg_get_to_tag(response, to_tag);
    const std::string to = osip_msg_get_to(response);
    const std::string from = osip_msg_get_from(response);
    if (to.empty() && from.empty() && to_tag.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(_mutex);

    auto iterator = _txs.find(tid);
    if (iterator == _txs.end()) {
        return false;
    }

    Transaction &transaction = iterator->second;
    if (!to.empty()) {
        transaction.to = to;
    }
    if (!from.empty()) {
        transaction.from = from;
    }
    if (!to_tag.empty()) {
        transaction.to_tag = to_tag;
        transaction.established = true;
    }
    return true;
}

void TransactionManager::terminate(int tid) {
    if (tid <= 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    auto iterator = _txs.find(tid);
    if (iterator == _txs.end()) {
        return;
    }
    int did = iterator->second.did;
    _txs.erase(iterator);
    if (did > 0) {
        _dialog_to_tid.erase(did);
    }
    Logger::tag(LOG_TAG).d_fmt("事务已终止 tid=%d", tid);
}

void TransactionManager::terminate_by_dialog(int did) {
    if (did <= 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    auto dialog_iterator = _dialog_to_tid.find(did);
    if (dialog_iterator == _dialog_to_tid.end()) {
        return;
    }
    _txs.erase(dialog_iterator->second);
    _dialog_to_tid.erase(dialog_iterator);
    Logger::tag(LOG_TAG).d_fmt("对话已终止 did=%d", did);
}

void TransactionManager::terminate_all() {
    std::lock_guard<std::mutex> lock(_mutex);
    _txs.clear();
    _dialog_to_tid.clear();
    Logger::tag(LOG_TAG).d("所有事务已终止");
}

bool TransactionManager::send_request(osip_message_t *message, int tid) {
    if (!message || tid <= 0 || !_transport_ptr) {
        return false;
    }

    char *buffer = nullptr;
    size_t length = 0;
    if (osip_message_to_str(message, &buffer, &length) != 0 || !buffer) {
        Logger::tag(LOG_TAG).e("序列化请求失败");
        return false;
    }
    std::string raw(buffer, length);
    osip_free(buffer)

    Logger::tag(LOG_TAG).d_box()
            .add_fmt("发送 SIP 请求 tid=%d", tid)
            .add_block(raw)
            .print();

    const bool sent = _transport_ptr->send(raw);
    if (!sent) {
        Logger::tag(LOG_TAG).e_fmt("发送请求失败 tid=%d", tid);
        return false;
    }

    std::lock_guard<std::mutex> lock(_mutex);
    auto iterator = _txs.find(tid);
    if (iterator == _txs.end()) {
        return false;
    }
    iterator->second.state = TxState::SENT;
    return true;
}

bool TransactionManager::send_response(osip_message_t *message, int tid) {
    if (!message || tid <= 0 || !_transport_ptr) {
        return false;
    }

    char *buffer = nullptr;
    std::size_t length = 0;
    if (osip_message_to_str(message, &buffer, &length) != 0 || !buffer) {
        Logger::tag(LOG_TAG).e("序列化响应失败");
        return false;
    }
    std::string raw(buffer, length);
    osip_free(buffer)

    const bool sent = _transport_ptr->send(raw);
    if (!sent) {
        Logger::tag(LOG_TAG).e_fmt("发送响应失败 tid=%d", tid);
    }
    return sent;
}

std::string TransactionManager::generate_branch() {
    // RFC3261: branch 必须以 "z9hG4bK" 开头
    static thread_local std::mt19937_64 random_engine(std::random_device{ }());
    std::uniform_int_distribution<uint64_t> dist(0, UINT64_MAX);
    char buffer[32] = { };
    snprintf(buffer,
             sizeof(buffer),
             "z9hG4bK%016llx",
             static_cast<unsigned long long>(dist(random_engine)));
    return buffer;
}

std::string TransactionManager::generate_call_id(const std::string &host) {
    static thread_local std::mt19937_64 random_engine(std::random_device{ }());
    std::uniform_int_distribution<uint64_t> dist(0, UINT64_MAX);
    char buffer[128] = { };
    snprintf(buffer,
             sizeof(buffer),
             "%016llx@%s",
             static_cast<unsigned long long>(dist(random_engine)),
             host.c_str());
    return buffer;
}

std::string TransactionManager::generate_tag() {
    static thread_local std::mt19937_64 random_engine(std::random_device{ }());
    std::uniform_int_distribution<uint64_t> distribution(0, UINT64_MAX);
    char buffer[32];
    snprintf(buffer,
             sizeof(buffer),
             "%016llx",
             static_cast<unsigned long long>(distribution(random_engine)));
    return buffer;
}

const char *TransactionManager::tx_method_name(TxMethod method) const {
    switch (method) {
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
        case TxMethod::OTHER:
        default:
            return "UNKNOWN";
    }
}