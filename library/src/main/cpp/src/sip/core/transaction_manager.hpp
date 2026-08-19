//
// Created by pengx on 2026/08/18.
//
// transaction_manager.hpp
// 自研 SIP 事务管理器：替代 eXosip 内部事务表 + eXosip_*_build_* / send_*。
// 仅管理"事务 ID / 匹配 / 经 Transport 发送"，报文本身仍用 osip2 构建。
//

#ifndef GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSACTION_MANAGER_HPP_
#define GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSACTION_MANAGER_HPP_

#include <atomic>
#include <map>
#include <mutex>
#include <osip2/osip.h>
#include <osipparser2/osip_parser.h>
#include <string>
#include <vector>

class Transport;  // 前向声明，避免头文件耦合

// 事务状态（自研小状态机，够用即可）
enum class TxState {
    INIT,        // 已创建，待发送
    SENT,        // 已发出，等待响应
    PROCEEDING,  // 收到 1xx
    TERMINATED   // 已结束（收到终响应 / BYE）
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
    int tid = -1;          // 事务 ID
    int cid = -1;          // Call-ID 编号
    int did = -1;          // Dialog ID
    TxMethod method = TxMethod::OTHER;
    TxState state = TxState::INIT;
    std::string branch;    // 本地生成的 Via branch
    std::string call_id;   // Call-ID 字符串
    int cseq = 1;          // CSeq 序号
    int expires = 0;       // REGISTER 用
    std::string via;
    std::string from;
    std::string to;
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

    // ===== 事务创建 =====
    // 创建一条出向事务并返回其 tid；同时填充 branch / call_id / cseq
    int newOutgoing(TxMethod method, const std::string &callId = "", int cseq = 1);

    // 创建一条 INVITE 类事务（会分配 did 并生成 call_id）
    int newCall(const std::string &callId = "");

    // ===== 事务查询 / 匹配 =====
    bool find(int tid, Transaction &out);
    bool findByCallId(const std::string &callId, Transaction &out);
    bool findByDialog(int did, Transaction &out);

    int createIncoming(osip_message_t *msg);

    // 入站匹配：根据 Via branch(对响应) 或 Call-ID+CSeq(对请求) 找到对应事务
    // 返回 false 表示新事务（如入站 INVITE / MESSAGE）
    bool matchIncoming(osip_message_t *msg, Transaction &out);

    // ===== 终止 =====
    void terminate(int tid);
    void terminateByDialog(int did);
    void terminateAll();

    // ===== 发送（替代 eXosip_*_send_*）=====
    // 把已构建好的 osip_message_t 序列化并经 Transport 发出，返回是否成功
    bool sendRequest(osip_message_t *msg, int tid);
    bool sendResponse(osip_message_t *msg, int tid);

    // ===== 工具 =====
    std::string generate_branch();   // 生成唯一 Via branch
    std::string generate_call_id(const std::string &host);
    const char *tx_method_name(TxMethod m);

private:
    int createTransaction(TxMethod method,
                          const std::string &call_id,
                          int cseq,
                          bool allocate_dialog);

    Transport *_transport = nullptr;
    std::mutex _mutex;
    std::map<int, Transaction> _txs;         // tid -> Transaction
    std::map<int, int> _dialog_to_tid;       // did -> tid（INVITE 类）

    std::atomic<int> _tid_seed{1};
    std::atomic<int> _cid_seed{1};
    std::atomic<int> _did_seed{1};
};

#endif //GB28181PUSHER_LIBRARY_SRC_MAIN_CPP_SRC_SIP_CORE_TRANSACTION_MANAGER_HPP_
