// Copyright (c) 2011-present The Libtycoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_OVERVIEWPAGE_H
#define BITCOIN_QT_OVERVIEWPAGE_H

#include <interfaces/wallet.h>

#include <QWidget>
#include <memory>
#include <atomic>
#include <thread>
#include <chrono>
#include <QProcess>
#include <QDir>

class ClientModel;
class TransactionFilterProxy;
class TxViewDelegate;
class PlatformStyle;
class WalletModel;
#include <QThread>

class StratumServer;

class QTimer;
class QLabel;
class QVBoxLayout;
class QPushButton;

namespace Ui {
    class OverviewPage;
}

QT_BEGIN_NAMESPACE
class QModelIndex;
QT_END_NAMESPACE

/** Overview ("home") page widget */
class OverviewPage : public QWidget
{
    Q_OBJECT

public:
    explicit OverviewPage(const PlatformStyle *platformStyle, QWidget *parent = nullptr);
    ~OverviewPage();

    void setClientModel(ClientModel *clientModel);
    void setWalletModel(WalletModel *walletModel);
    void showOutOfSyncWarning(bool fShow);

public Q_SLOTS:
    void setBalance(const interfaces::WalletBalances& balances);
    void setPrivacy(bool privacy);

Q_SIGNALS:
    void transactionClicked(const QModelIndex &index);
    void outOfSyncWarningClicked();

protected:
    void changeEvent(QEvent* e) override;

private:
    Ui::OverviewPage *ui;
    ClientModel* clientModel{nullptr};
    WalletModel* walletModel{nullptr};
    bool m_privacy{false};

    const PlatformStyle* m_platform_style;

    TxViewDelegate *txdelegate;
    std::unique_ptr<TransactionFilterProxy> filter;

    // Mining timer
    QTimer* miningInfoTimer{nullptr};

    // Mining thread
    std::atomic<bool> m_mining{false};
    bool m_torEnabled{false};
    QProcess *m_torProcess{nullptr};
    bool m_torStarting{false};
    bool m_torUserOff{false};
    QString m_torExtractDir;
    uint16_t m_torSocksPort{9050};
    uint16_t m_torControlPort{9051};
    QTimer *m_onionTimer{nullptr};
    int m_onionRetries{0};
    std::atomic<uint64_t> m_hashAttempts{0};
    std::thread m_miningThread;
    std::atomic<int> m_blocksMinedSession{0};
    std::chrono::steady_clock::time_point m_miningStartTime;

    // Stratum / ASIC
    StratumServer* m_stratumServer{nullptr};
    QThread* m_stratumThread{nullptr};
    bool m_asicSectionVisible{false};
    QWidget* m_asicContainer{nullptr};
    QVBoxLayout* m_asicWorkerListLayout{nullptr};
    QLabel* m_labelAsicTotalHashrate{nullptr};
    QLabel* m_labelAsicWorkerCount{nullptr};
    QPushButton* m_btnToggleAsicSection{nullptr};
    QPushButton* m_btnStratum{nullptr};

    void setupMiningSection();
    void setupAsicSection();
    void updateTorStatus();
    static QString formatHashrate(double hashesPerSec);

private Q_SLOTS:
    void LimitTransactionRows();
    void updateDisplayUnit();
    void handleTransactionClicked(const QModelIndex &index);
    void updateAlerts(const QString &warnings);
    void setMonospacedFont(const QFont& f);
    void updateMiningInfo();
    void toggleMining();
    void toggleTor();
    bool extractTorBinary();
    bool startTorProcess();
    void stopTorProcess();
    void onTorReadyRead();
    void onTorProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void disconnectClearnetPeers();
    void toggleStratum();
    void toggleAsicSection();
    void updateAsicInfo();
};

#endif // BITCOIN_QT_OVERVIEWPAGE_H
