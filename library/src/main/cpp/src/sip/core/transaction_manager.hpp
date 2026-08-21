//
// Created by pengx on 2026/08/18.
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSACTION_MANAGER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSACTION_MANAGER_HPP_

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <osip2/osip.h>
#include <osipparser2/osip_parser.h>

class Transport;  // 前向声明，避免头文件耦合

enum class TxState {
    INIT,
    SENT,
    PROCEEDING,
    TERMINATED
};

// 事务类型
enum class TxMethod {
    REGISTER,
    MESSAGE,
    INVITE,
    BYE,
    ACK,
    SUBSCRIBE,
    OTHER
};

struct Transaction {
    int tid = -1;
    int cid = -1;
    int did = -1;

    TxMethod method = TxMethod::OTHER;
    TxState state = TxState::INIT;

    // 当前事务的 Via branch。
    // 出向事务由本地生成，入向事务从收到的请求中提取。
    std::string branch;

    std::string call_id;
    int cseq = 1;
    int expires = 0;

    // 入站请求原始头部，用于构造响应。
    std::string via;
    std::string from;
    std::string to;

    // 对话信息。
    std::string from_tag;
    std::string to_tag;
    std::string remote_target;
    std::vector<std::string> route_set;

    int local_cseq = 1;
    int remote_cseq = 0;
    bool established = false;
};

class TransactionManager {
public:
    explicit TransactionManager(Transport *transport);

    ~TransactionManager() = default;

    TransactionManager(const TransactionManager &) = delete;
    TransactionManager &operator=(const TransactionManager &) = delete;

    // 创建出向 INVITE 事务，并分配 dialog id。
    int new_outgoing(TxMethod method, const std::string &call_id = "", int cseq = 1);

    // 创建一条 INVITE 类事务（会分配 did 并生成 call_id）
    int new_call(const std::string &call_id = "");

    // 按 tid 查询事务，结果以值拷贝返回。
    bool find(int tid, Transaction &out);

    // 按 Call-ID 查询事务，结果以值拷贝返回。
    bool find_by_call_id(const std::string &call_id, Transaction &out);

    // 按 dialog id 查询事务，结果以值拷贝返回。
    bool find_by_dialog(int did, Transaction &out);

    // 只查找 INVITE 对话，避免同一个 Call-ID 下误匹配其他事务。
    int find_invite_by_call_id(const std::string &call_id, Transaction &out);

    // 根据入站 SIP 请求创建事务。
    // 如果同一请求已经存在，返回已有 tid。
    int create_incoming(osip_message_t *message);

    // 匹配响应或对话内请求。
    //
    // 响应优先使用 Via branch 匹配；
    // 请求使用 Call-ID + CSeq number + CSeq method 匹配。
    //
    // 返回 true 表示匹配成功，out 为事务副本。
    bool match_incoming(osip_message_t *message, Transaction &out);

    // 更新事务的本地 To-tag。
    bool update_to_tag(int tid, const std::string &to_tag);

    // 从响应中更新对话信息。
    bool update_from_response(int tid, osip_message_t *response);

    // 删除单个事务。
    void terminate(int tid);

    // 删除指定对话及其关联事务。
    void terminate_by_dialog(int did);

    // 删除所有事务和对话。
    void terminate_all();

    // 序列化并发送 SIP 请求。
    bool send_request(osip_message_t *message, int tid);

    // 序列化并发送 SIP 响应。
    bool send_response(osip_message_t *message, int tid);

    // 生成 RFC 3261 branch。
    std::string generate_branch();

    // 生成 Call-ID。
    std::string generate_call_id(const std::string &host);

    // 生成对话 tag。
    std::string generate_tag();

    // 将事务枚举转换为 SIP 方法名。
    const char *tx_method_name(TxMethod method) const;

private:
    Transport *_transport_ptr = nullptr;

    mutable std::mutex _mutex;

    // tid -> Transaction。
    std::map<int, Transaction> _txs;

    // did -> INVITE transaction tid。
    std::map<int, int> _dialog_to_tid;

    std::atomic<int> _tid_seed{1};
    std::atomic<int> _cid_seed{1};
    std::atomic<int> _did_seed{1};

    int create_transaction(TxMethod method,
                           const std::string &call_id,
                           int cseq,
                           bool allocate_dialog);

    TxMethod method_from_name(const std::string &method);
};

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSACTION_MANAGER_HPP_
