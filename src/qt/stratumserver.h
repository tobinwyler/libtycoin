// Copyright (c) 2024-present The Libtycoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef LIBTYCOIN_QT_STRATUMSERVER_H
#define LIBTYCOIN_QT_STRATUMSERVER_H

#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>

#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <set>
#include <chrono>

class ClientModel;
class WalletModel;

struct StratumWorker {
    QTcpSocket* socket{nullptr};
    QString workerName;
    QString extraNonce1;      // unique per worker
    bool authorised{false};
    bool subscribed{false};
    std::chrono::steady_clock::time_point connectedAt;
    std::chrono::steady_clock::time_point lastShareTime;
    uint64_t sharesAccepted{0};
    uint64_t sharesRejected{0};
    double estimatedHashrate{0.0};  // H/s
};

struct StratumJob {
    QString jobId;
    std::string blockTemplatePrevHash;
    std::string coinbase1;
    std::string coinbase2;
    std::vector<std::string> merkleBranch;
    std::string version;
    std::string nbits;
    std::string ntime;
    bool cleanJobs{true};
    int height{0};
    double difficulty{1.0};
};

class StratumServer : public QObject
{
    Q_OBJECT

public:
    explicit StratumServer(QObject* parent = nullptr);
    ~StratumServer();

    bool start(uint16_t port = 3333);
    void stop();

public Q_SLOTS:
    void startServer() { start(3333); }
    void stopServer() { stop(); }
    bool isRunning() const { return m_running; }

    void setClientModel(ClientModel* model) { m_clientModel = model; }
    void setWalletModel(WalletModel* model) { m_walletModel = model; }

    // Worker info for UI
    int connectedWorkerCount() const;
    std::vector<StratumWorker> getWorkers() const;
    double totalHashrate() const;

    // Individual ASIC control
    void disconnectWorkerByName(const QString& name);
    void setWorkerBlocked(const QString& name, bool blocked);
    bool isWorkerBlocked(const QString& name) const;
    QStringList getBlockedWorkers() const;

Q_SIGNALS:
    void workerConnected(const QString& name);
    void workerDisconnected(const QString& name);
    void workerHashrateUpdated();
    void blockFound(int height);
    void serverError(const QString& message);
    void serverStarted();
    void serverStopped();

private Q_SLOTS:
    void onNewConnection();
    void onWorkerData();
    void onWorkerDisconnected();
    void updateJobs();
    void updateWorkerHashrates();

private:
    void handleMessage(QTcpSocket* socket, const QJsonObject& msg);
    void handleSubscribe(QTcpSocket* socket, const QJsonObject& msg);
    void handleAuthorise(QTcpSocket* socket, const QJsonObject& msg);
    void handleSubmit(QTcpSocket* socket, const QJsonObject& msg);

    void sendToWorker(QTcpSocket* socket, const QJsonObject& msg);
    void sendNotify(QTcpSocket* socket, const StratumJob& job);
    void sendDifficulty(QTcpSocket* socket, double diff);
    void broadcastJob(const StratumJob& job);

    bool buildBlockTemplate(StratumJob& job);
    bool validateShare(const StratumWorker& worker, const QString& jobId,
                       const QString& extraNonce2, const QString& ntime,
                       const QString& nonce);

    QString generateExtraNonce1();

    QTcpServer* m_server{nullptr};
    QTimer* m_jobTimer{nullptr};
    QTimer* m_hashrateTimer{nullptr};

    ClientModel* m_clientModel{nullptr};
    WalletModel* m_walletModel{nullptr};

    mutable std::mutex m_mutex;
    std::vector<StratumWorker> m_workers;
    std::set<QString> m_blockedWorkers;
    StratumJob m_currentJob;
    std::atomic<bool> m_running{false};
    uint32_t m_extraNonceCounter{0};
    double m_poolDifficulty{1.0};

    // Track last known block height to detect new blocks
    int m_lastBlockHeight{0};
};

#endif // LIBTYCOIN_QT_STRATUMSERVER_H
