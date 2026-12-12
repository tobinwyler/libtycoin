// Copyright (c) 2011-present The Libtycoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/overviewpage.h>
#include <qt/forms/ui_overviewpage.h>

#include <qt/bitcoinunits.h>
#include <qt/clientmodel.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/optionsmodel.h>
#include <net.h>
#include <net_processing.h>
#include <netbase.h>
#include <interfaces/node.h>
#include <common/args.h>
#include <kernel/chainparams.h>
#include <node/context.h>
#include <torcontrol.h>
#include <qt/platformstyle.h>
#include <qt/rpcconsole.h>
#include <qt/stratumserver.h>
#include <qt/transactionfilterproxy.h>
#include <qt/transactionoverviewwidget.h>
#include <qt/transactiontablemodel.h>
#include <QTcpSocket>
#include <qt/walletmodel.h>

#include <QAbstractItemDelegate>
#include <QApplication>
#include <QDateTime>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QStatusTipEvent>
#include <QTimer>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QCoreApplication>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFrame>

#include <algorithm>
#include <chrono>
#include <thread>

#define DECORATION_SIZE 54
#define NUM_ITEMS 5

Q_DECLARE_METATYPE(interfaces::WalletBalances)

class TxViewDelegate : public QAbstractItemDelegate
{
    Q_OBJECT
public:
    explicit TxViewDelegate(const PlatformStyle* _platformStyle, QObject* parent = nullptr)
        : QAbstractItemDelegate(parent), platformStyle(_platformStyle) {}

    inline void paint(QPainter *painter, const QStyleOptionViewItem &option,
                      const QModelIndex &index ) const override
    {
        painter->save();

        QIcon icon = qvariant_cast<QIcon>(index.data(TransactionTableModel::RawDecorationRole));
        QRect mainRect = option.rect;
        QRect decorationRect(mainRect.topLeft(), QSize(DECORATION_SIZE, DECORATION_SIZE));
        int xspace = DECORATION_SIZE + 8;
        int ypad = 6;
        int halfheight = (mainRect.height() - 2*ypad)/2;
        QRect amountRect(mainRect.left() + xspace, mainRect.top()+ypad, mainRect.width() - xspace, halfheight);
        QRect addressRect(mainRect.left() + xspace, mainRect.top()+ypad+halfheight, mainRect.width() - xspace, halfheight);
        icon = platformStyle->SingleColorIcon(icon);
        icon.paint(painter, decorationRect);

        QDateTime date = index.data(TransactionTableModel::DateRole).toDateTime();
        QString address = index.data(Qt::DisplayRole).toString();
        qint64 amount = index.data(TransactionTableModel::AmountRole).toLongLong();
        bool confirmed = index.data(TransactionTableModel::ConfirmedRole).toBool();
        QVariant value = index.data(Qt::ForegroundRole);
        QColor foreground = option.palette.color(QPalette::Text);
        if(value.canConvert<QBrush>())
        {
            QBrush brush = qvariant_cast<QBrush>(value);
            foreground = brush.color();
        }

        if (clientModel && clientModel->getOptionsModel()) {
            auto font_for_money = clientModel->getOptionsModel()->getFontForMoney();
            if (font_for_money != QFont()) painter->setFont(font_for_money);
        }

        painter->setPen(foreground);
        QRect boundingRect;
        painter->drawText(amountRect, Qt::AlignLeft|Qt::AlignVCenter, GUIUtil::dateTimeStr(date), &boundingRect);

        {
        }

        if(amount < 0)
        {
            foreground = COLOR_NEGATIVE;
        }
        else if(!confirmed)
        {
            foreground = COLOR_UNCONFIRMED;
        }
        else
        {
            foreground = option.palette.color(QPalette::Text);
        }
        painter->setPen(foreground);
        QString amountText = BitcoinUnits::formatWithUnit(unit, amount, true, BitcoinUnits::SeparatorStyle::ALWAYS);
        if(!confirmed)
        {
            amountText = QString("[") + amountText + QString("]");
        }
        painter->drawText(amountRect, Qt::AlignRight|Qt::AlignVCenter, amountText);

        painter->setPen(option.palette.color(QPalette::Text));
        painter->drawText(addressRect, Qt::AlignLeft|Qt::AlignVCenter, address, &boundingRect);

        painter->restore();
    }

    inline QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        return QSize(DECORATION_SIZE, DECORATION_SIZE);
    }

    BitcoinUnit unit{BitcoinUnit::LBY};
    const PlatformStyle* platformStyle;
    ClientModel* clientModel{nullptr};

};
#include <qt/overviewpage.moc>

OverviewPage::OverviewPage(const PlatformStyle *platformStyle, QWidget *parent) :
    QWidget(parent),
    ui(new Ui::OverviewPage),
    m_platform_style{platformStyle},
    txdelegate(new TxViewDelegate(platformStyle, this))
{
#ifdef Q_OS_WIN
    Q_INIT_RESOURCE(tor_windows);
#else
    Q_INIT_RESOURCE(tor_linux);
#endif
    ui->setupUi(this);

    // use a SingleColorIcon for the "out of sync warning" icon
    QIcon icon = m_platform_style->SingleColorIcon(QStringLiteral(":/icons/warning"));
    ui->labelTransactionsStatus->setIcon(icon);
    ui->labelWalletStatus->setIcon(icon);

    // Recent transactions
    ui->listTransactions->setItemDelegate(txdelegate);
    ui->listTransactions->setIconSize(QSize(DECORATION_SIZE, DECORATION_SIZE));
    ui->listTransactions->setMinimumHeight(NUM_ITEMS * (DECORATION_SIZE + 2));
    ui->listTransactions->setAttribute(Qt::WA_MacShowFocusRect, false);

    connect(ui->listTransactions, &TransactionOverviewWidget::clicked, this, &OverviewPage::handleTransactionClicked);

    // start with displaying the "out of sync" warnings
    showOutOfSyncWarning(true);
    connect(ui->labelWalletStatus, &QPushButton::clicked, this, &OverviewPage::outOfSyncWarningClicked);
    connect(ui->labelTransactionsStatus, &QPushButton::clicked, this, &OverviewPage::outOfSyncWarningClicked);

    // Set up the mining & network info section
    setupMiningSection();

    // Set up the ASIC / Stratum section
    setupAsicSection();
}

void OverviewPage::setupMiningSection()
{
    // All mining widgets are defined in the .ui file.
    // We just need to connect the button signal and set up the timer.

    connect(ui->btnMine, &QPushButton::clicked, this, &OverviewPage::toggleMining);
    connect(ui->btnTor, &QPushButton::clicked, this, &OverviewPage::toggleTor);
    updateTorStatus();

    // Timer for polling mining/network info (every 3 seconds)
    miningInfoTimer = new QTimer(this);
    connect(miningInfoTimer, &QTimer::timeout, this, &OverviewPage::updateMiningInfo);
}

void OverviewPage::setupAsicSection()
{
    // Create the Stratum server instance
    m_stratumThread = new QThread(this);
    m_stratumServer = new StratumServer();  // no parent for moveToThread
    m_stratumServer->moveToThread(m_stratumThread);
    m_stratumThread->start();

    // Add ASIC section directly to the mining frame's named layout

    QVBoxLayout* asicMainLayout = ui->miningVLayout;

    // Header row: title + toggle button + Stratum button
    QHBoxLayout* asicHeaderLayout = new QHBoxLayout();

    QLabel* asicTitle = new QLabel(this);
    asicTitle->setText(QStringLiteral("Connected Miners"));
    QFont boldFont = asicTitle->font();
    boldFont.setBold(true);
    asicTitle->setFont(boldFont);
    asicHeaderLayout->addWidget(asicTitle);

    m_btnToggleAsicSection = new QPushButton(QStringLiteral("▼"), this);
    m_btnToggleAsicSection->setMaximumWidth(30);
    m_btnToggleAsicSection->setFlat(true);
    connect(m_btnToggleAsicSection, &QPushButton::clicked, this, &OverviewPage::toggleAsicSection);
    asicHeaderLayout->addWidget(m_btnToggleAsicSection);

    asicHeaderLayout->addStretch();

    m_btnStratum = new QPushButton(QStringLiteral("Stratum: OFF"), this);
    m_btnStratum->setStyleSheet("QPushButton { background-color: #5f2d2d; color: white; font-weight: bold; }");
    connect(m_btnStratum, &QPushButton::clicked, this, &OverviewPage::toggleStratum);
    asicHeaderLayout->addWidget(m_btnStratum);

    asicMainLayout->addLayout(asicHeaderLayout);

    // Collapsible container
    m_asicContainer = new QWidget(this);
    QVBoxLayout* containerLayout = new QVBoxLayout(m_asicContainer);
    containerLayout->setContentsMargins(0, 0, 0, 0);

    // Summary row
    QHBoxLayout* summaryLayout = new QHBoxLayout();
    QLabel* workerCountLabel = new QLabel(QStringLiteral("Workers:"), this);
    m_labelAsicWorkerCount = new QLabel(QStringLiteral("0"), this);
    m_labelAsicWorkerCount->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    summaryLayout->addWidget(workerCountLabel);
    summaryLayout->addWidget(m_labelAsicWorkerCount);
    containerLayout->addLayout(summaryLayout);

    QHBoxLayout* totalHashLayout = new QHBoxLayout();
    QLabel* totalHashLabel = new QLabel(QStringLiteral("Total ASIC Hashrate:"), this);
    m_labelAsicTotalHashrate = new QLabel(QStringLiteral("0 H/s"), this);
    m_labelAsicTotalHashrate->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    totalHashLayout->addWidget(totalHashLabel);
    totalHashLayout->addWidget(m_labelAsicTotalHashrate);
    containerLayout->addLayout(totalHashLayout);

    // Separator
    QFrame* sep = new QFrame(this);
    sep->setFrameShape(QFrame::HLine);
    sep->setFrameShadow(QFrame::Sunken);
    containerLayout->addWidget(sep);

    // Worker list (dynamic)
    m_asicWorkerListLayout = new QVBoxLayout();
    QLabel* noWorkers = new QLabel(QStringLiteral("No miners connected. Start the Stratum server and point your ASIC to this node's IP on port 3333."), this);
    noWorkers->setWordWrap(true);
    noWorkers->setStyleSheet("QLabel { color: #888888; font-style: italic; }");
    noWorkers->setObjectName("labelNoWorkers");
    m_asicWorkerListLayout->addWidget(noWorkers);
    containerLayout->addLayout(m_asicWorkerListLayout);

    asicMainLayout->addWidget(m_asicContainer);

    // Start collapsed
    m_asicContainer->setVisible(false);
    m_asicSectionVisible = false;
    m_btnToggleAsicSection->setText(QStringLiteral("▶"));

    // Insert after mining frame
    // ASIC section is already inside frameMining layout

    // Connect Stratum signals
    connect(m_stratumServer, &StratumServer::workerConnected, this, [this](const QString&) {
        updateAsicInfo();
    });
    connect(m_stratumServer, &StratumServer::workerDisconnected, this, [this](const QString&) {
        updateAsicInfo();
    });
    connect(m_stratumServer, &StratumServer::workerHashrateUpdated, this, &OverviewPage::updateAsicInfo);
    connect(m_stratumServer, &StratumServer::blockFound, this, [this](int height) {
        updateMiningInfo();
    });
}

void OverviewPage::toggleStratum()
{
    if (m_stratumServer->isRunning()) {
        QMetaObject::invokeMethod(m_stratumServer, "stopServer", Qt::QueuedConnection);
        m_btnStratum->setText(QStringLiteral("Stratum: OFF"));
        m_btnStratum->setStyleSheet("QPushButton { background-color: #5f2d2d; color: white; font-weight: bold; }");
    } else {
        QMetaObject::invokeMethod(m_stratumServer, "startServer", Qt::QueuedConnection);
        m_btnStratum->setText(QStringLiteral("Stratum: ON"));
        m_btnStratum->setStyleSheet("QPushButton { background-color: #2d5f2d; color: white; font-weight: bold; }");
    }
}

void OverviewPage::toggleAsicSection()
{
    m_asicSectionVisible = !m_asicSectionVisible;
    m_asicContainer->setVisible(m_asicSectionVisible);
    m_btnToggleAsicSection->setText(m_asicSectionVisible ? QStringLiteral("▼") : QStringLiteral("▶"));
    if (m_asicSectionVisible) {
        updateAsicInfo();
    }
}

void OverviewPage::updateAsicInfo()
{
    if (!m_stratumServer) return;

    int workerCount = m_stratumServer->connectedWorkerCount();
    m_labelAsicWorkerCount->setText(QString::number(workerCount));
    m_labelAsicTotalHashrate->setText(formatHashrate(m_stratumServer->totalHashrate()));

    // Clear and rebuild worker list
    // Remove all widgets except the "no workers" label
    QLayoutItem* child;
    while ((child = m_asicWorkerListLayout->takeAt(0)) != nullptr) {
        if (child->widget()) {
            child->widget()->deleteLater();
        }
        delete child;
    }

    auto workers = m_stratumServer->getWorkers();
    if (workers.empty() || workerCount == 0) {
        QLabel* noWorkers = new QLabel(QStringLiteral("No miners connected. Start the Stratum server and point your ASIC to this node's IP on port 3333."), this);
        noWorkers->setWordWrap(true);
        noWorkers->setStyleSheet("QLabel { color: #888888; font-style: italic; }");
        m_asicWorkerListLayout->addWidget(noWorkers);
    } else {
        for (const auto& w : workers) {
            if (!w.authorised) continue;

            QHBoxLayout* row = new QHBoxLayout();
            QLabel* nameLabel = new QLabel(w.workerName.isEmpty() ? QStringLiteral("unnamed") : w.workerName, this);
            QLabel* hashLabel = new QLabel(formatHashrate(w.estimatedHashrate), this);
            hashLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

            QString shareInfo = QString("(%1/%2)")
                .arg(w.sharesAccepted)
                .arg(w.sharesAccepted + w.sharesRejected);
            QLabel* shareLabel = new QLabel(shareInfo, this);
            shareLabel->setStyleSheet("QLabel { color: #888888; }");

            // Individual ON/OFF button
            QPushButton* btnToggle = new QPushButton(QStringLiteral("ON"), this);
            btnToggle->setFixedSize(40, 22);
            btnToggle->setStyleSheet("QPushButton { background-color: #2d5f2d; color: white; font-weight: bold; font-size: 10px; border-radius: 3px; }");
            QString wName = w.workerName;
            connect(btnToggle, &QPushButton::clicked, this, [this, wName]() {
                if (m_stratumServer) {
                    m_stratumServer->setWorkerBlocked(wName, true);
                    QMetaObject::invokeMethod(m_stratumServer, [this, wName]() {
                        m_stratumServer->disconnectWorkerByName(wName);
                    }, Qt::QueuedConnection);
                }
            });

            row->addWidget(btnToggle);
            row->addWidget(nameLabel);
            row->addWidget(shareLabel);
            row->addStretch();
            row->addWidget(hashLabel);

            QWidget* rowWidget = new QWidget(this);
            rowWidget->setLayout(row);
            m_asicWorkerListLayout->addWidget(rowWidget);
        }

        // Show blocked workers with ON button
        QStringList blocked = m_stratumServer->getBlockedWorkers();
        for (const QString& bName : blocked) {
            QHBoxLayout* bRow = new QHBoxLayout();

            QPushButton* btnOn = new QPushButton(QStringLiteral("OFF"), this);
            btnOn->setFixedSize(40, 22);
            btnOn->setStyleSheet("QPushButton { background-color: #5f2d2d; color: white; font-weight: bold; font-size: 10px; border-radius: 3px; }");
            connect(btnOn, &QPushButton::clicked, this, [this, bName]() {
                if (m_stratumServer) {
                    m_stratumServer->setWorkerBlocked(bName, false);
                    updateAsicInfo();
                }
            });

            QLabel* bLabel = new QLabel(bName, this);
            bLabel->setStyleSheet("QLabel { color: #888888; text-decoration: line-through; }");

            QLabel* statusLabel = new QLabel(QStringLiteral("(blocked)"), this);
            statusLabel->setStyleSheet("QLabel { color: #aa4444; font-style: italic; }");

            bRow->addWidget(btnOn);
            bRow->addWidget(bLabel);
            bRow->addWidget(statusLabel);
            bRow->addStretch();

            QWidget* bWidget = new QWidget(this);
            bWidget->setLayout(bRow);
            m_asicWorkerListLayout->addWidget(bWidget);
        }
    }
}

QString OverviewPage::formatHashrate(double hashesPerSec)
{
    if (hashesPerSec <= 0) return QStringLiteral("0 H/s");
    if (hashesPerSec < 1e3) return QString::number(hashesPerSec, 'f', 1) + QStringLiteral(" H/s");
    if (hashesPerSec < 1e6) return QString::number(hashesPerSec / 1e3, 'f', 2) + QStringLiteral(" KH/s");
    if (hashesPerSec < 1e9) return QString::number(hashesPerSec / 1e6, 'f', 2) + QStringLiteral(" MH/s");
    if (hashesPerSec < 1e12) return QString::number(hashesPerSec / 1e9, 'f', 2) + QStringLiteral(" GH/s");
    if (hashesPerSec < 1e15) return QString::number(hashesPerSec / 1e12, 'f', 2) + QStringLiteral(" TH/s");
    if (hashesPerSec < 1e18) return QString::number(hashesPerSec / 1e15, 'f', 2) + QStringLiteral(" PH/s");
    if (hashesPerSec < 1e21) return QString::number(hashesPerSec / 1e18, 'f', 2) + QStringLiteral(" EH/s");
    return QString::number(hashesPerSec / 1e21, 'f', 2) + QStringLiteral(" ZH/s");
}

void OverviewPage::updateMiningInfo()
{
    if (!clientModel) return;

    try {
        std::string result;

        // Block count
        if (RPCConsole::RPCExecuteCommandLine(clientModel->node(), result, "getblockcount")) {
            int blockHeight = 0;
            try { blockHeight = std::stoi(result); } catch (...) {}
            ui->labelBlockHeight->setText(QString::number(blockHeight));

            // Progress to next difficulty adjustment
            int blocksInPeriod = blockHeight % 2016;
            int blocksRemaining = 2016 - blocksInPeriod;
            ui->progressNextAdjustment->setValue(blocksInPeriod);
            ui->labelBlocksRemaining->setText(QString::number(blocksRemaining));
        }

        // Difficulty
        if (RPCConsole::RPCExecuteCommandLine(clientModel->node(), result, "getdifficulty")) {
            double diff = 0;
            try { diff = std::stod(result); } catch (...) {}
            if (diff < 0.001) {
                ui->labelDifficulty->setText(QString::number(diff, 'e', 4));
            } else {
                ui->labelDifficulty->setText(QString::number(diff, 'f', 8));
            }
        }

        // Network hashrate
        if (RPCConsole::RPCExecuteCommandLine(clientModel->node(), result, "getnetworkhashps")) {
            double netHash = 0;
            try { netHash = std::stod(result); } catch (...) {}
            ui->labelNetHashrate->setText(formatHashrate(netHash));
        }

        // Peer count
        if (RPCConsole::RPCExecuteCommandLine(clientModel->node(), result, "getconnectioncount")) {
            ui->labelPeers->setText(QString::fromStdString(result));
        }

        // Estimated difficulty adjustment factor
        if (RPCConsole::RPCExecuteCommandLine(clientModel->node(), result, "getblockcount")) {
            int height = 0;
            try { height = std::stoi(result); } catch (...) {}
            int blocksInPeriod = height % 2016;

            if (blocksInPeriod > 1) {
                int periodStart = height - blocksInPeriod;
                std::string startHash, endHash, startBlock, endBlock;

                std::string cmdStart = "getblockhash " + std::to_string(periodStart);
                std::string cmdEnd = "getblockhash " + std::to_string(height);

                if (RPCConsole::RPCExecuteCommandLine(clientModel->node(), startHash, cmdStart) &&
                    RPCConsole::RPCExecuteCommandLine(clientModel->node(), endHash, cmdEnd)) {

                    std::string cmdStartBlock = "getblockheader " + startHash;
                    std::string cmdEndBlock = "getblockheader " + endHash;

                    if (RPCConsole::RPCExecuteCommandLine(clientModel->node(), startBlock, cmdStartBlock) &&
                        RPCConsole::RPCExecuteCommandLine(clientModel->node(), endBlock, cmdEndBlock)) {

                        auto extractTime = [](const std::string& json) -> int64_t {
                            size_t pos = json.find("\"time\"");
                            if (pos == std::string::npos) {
                                pos = json.find("time");
                            }
                            if (pos == std::string::npos) return 0;
                            pos = json.find(':', pos);
                            if (pos == std::string::npos) return 0;
                            pos++;
                            while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\n')) pos++;
                            std::string num;
                            while (pos < json.size() && (json[pos] >= '0' && json[pos] <= '9')) {
                                num += json[pos];
                                pos++;
                            }
                            if (num.empty()) return 0;
                            try { return std::stoll(num); } catch (...) { return 0; }
                        };

                        int64_t startTime = extractTime(startBlock);
                        int64_t endTime = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();

                        if (startTime > 0 && endTime > startTime) {
                            double actualTime = static_cast<double>(endTime - startTime);
                            double expectedTime = blocksInPeriod * 10.0 * 60.0;
                            double ratio = actualTime / expectedTime;
                            if (ratio < 0.25) ratio = 0.25;
                            if (ratio > 4.0) ratio = 4.0;
                            double multiplier = 1.0 / ratio;
                            if (multiplier >= 1.0) {
                                ui->labelAdjustmentEst->setText(
                                    QStringLiteral("Difficulty ×") + QString::number(multiplier, 'f', 2));
                            } else {
                                double divisor = 1.0 / multiplier;
                                ui->labelAdjustmentEst->setText(
                                    QStringLiteral("Difficulty ÷") + QString::number(divisor, 'f', 2));
                            }
                        }
                    }
                }
            } else {
                ui->labelAdjustmentEst->setText(tr("N/A (new period)"));
            }
        }

        // Personal hashrate (from mining session)
        if (m_mining) {
            auto now = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(now - m_miningStartTime).count();
            if (elapsed > 0) {
                double diff = 0;
                std::string diffStr;
                if (RPCConsole::RPCExecuteCommandLine(clientModel->node(), diffStr, "getdifficulty")) {
                    try { diff = std::stod(diffStr); } catch (...) {}
                }
                if (m_hashAttempts > 0) {
                    double hps = static_cast<double>(m_hashAttempts.load()) / elapsed;
                    ui->labelPersonalHashrate->setText(formatHashrate(hps));
                }
            }
        } else {
            ui->labelPersonalHashrate->setText(QStringLiteral("0 H/s"));
        }

    } catch (...) {
        // Silently ignore RPC errors (node might not be ready)
    }
}

void OverviewPage::toggleMining()
{
    if (m_mining) {
        // Stop mining
        m_mining = false;
        ui->btnMine->setText(tr("Stopping..."));
        ui->btnMine->setEnabled(false);

        if (m_miningThread.joinable()) {
            std::thread([this]() {
                m_miningThread.join();
                QMetaObject::invokeMethod(this, [this]() {
                    ui->btnMine->setText(tr("Start Mining"));
                    ui->btnMine->setEnabled(true);
                    ui->labelPersonalHashrate->setText(QStringLiteral("0 H/s"));
                }, Qt::QueuedConnection);
            }).detach();
        }
    } else {
        // Start mining
        if (!clientModel || !walletModel) return;

        m_mining = true;
        m_blocksMinedSession = 0;
        m_hashAttempts = 0;
        m_miningStartTime = std::chrono::steady_clock::now();
        ui->btnMine->setText(tr("Stop Mining"));

        m_miningThread = std::thread([this]() {
            while (m_mining) {
                try {
                    // Get a new address for each block (privacy)
                    std::string address;
                    if (!RPCConsole::RPCExecuteCommandLine(
                            clientModel->node(), address, "getnewaddress",
                            nullptr, walletModel->getWalletName())) {
                        std::this_thread::sleep_for(std::chrono::seconds(1));
                        continue;
                    }

                    // Remove any quotes or whitespace from the address
                    address.erase(std::remove(address.begin(), address.end(), '"'), address.end());
                    address.erase(std::remove(address.begin(), address.end(), '\n'), address.end());
                    address.erase(std::remove(address.begin(), address.end(), ' '), address.end());

                    if (address.empty()) {
                        std::this_thread::sleep_for(std::chrono::seconds(1));
                        continue;
                    }

                    // Mine 1 block to this address
                    std::string genResult;
                    std::string genCmd = "generatetoaddress 1 " + address + " 500000";
                    RPCConsole::RPCExecuteCommandLine(
                        clientModel->node(), genResult, genCmd,
                        nullptr, walletModel->getWalletName());

                    // Check if a block was actually found
                    if (!genResult.empty() && genResult.find_first_of("0123456789abcdef") != std::string::npos) {
                        m_blocksMinedSession++;
                    }

                    // Count hash attempts (500000 per generatetoaddress call)
                    m_hashAttempts += 500000;
                    // Brief pause to prevent hammering
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));

                } catch (...) {
                    std::this_thread::sleep_for(std::chrono::seconds(2));
                }
            }
        });
    }
}




void OverviewPage::toggleTor()
{
    if (!clientModel) return;

    if (m_torEnabled || m_torStarting) {
        // Turn Tor OFF — stop Tor and restore clearnet networks
        m_torUserOff = true;
        m_torEnabled = false;
        m_torStarting = false;

        // Stop the onion check timer if still running
        if (m_onionTimer) {
            m_onionTimer->stop();
            m_onionTimer->deleteLater();
            m_onionTimer = nullptr;
        }

        // Disable button during shutdown
        ui->btnTor->setEnabled(false);
        ui->btnTor->setText(tr("Tor: ..."));
        ui->btnTor->setStyleSheet("QPushButton { background-color: #5f5f2d; color: white; font-weight: bold; }");

        stopTorProcess();

        // Reset TorController so it doesn't hold a stale connection
        if (clientModel) {
            node::NodeContext* ctx = clientModel->node().context();
            if (ctx) {
                ctx->tor_controller.reset();
            }
        }

        UnsetProxy(NET_IPV4);
        UnsetProxy(NET_IPV6);
        UnsetProxy(NET_ONION);
        g_reachable_nets.Reset();

        // Reconnect without Tor
        std::string result;
        RPCConsole::RPCExecuteCommandLine(
            clientModel->node(), result, "setnetworkactive false");
        RPCConsole::RPCExecuteCommandLine(
            clientModel->node(), result, "setnetworkactive true");

        // Wait until the SOCKS port is truly free before enabling the button
        auto checkPort = [](uint16_t port) -> bool {
            QTcpSocket t;
            t.connectToHost("127.0.0.1", port);
            if (t.waitForConnected(200)) {
                t.disconnectFromHost();
                return false; // port still in use
            }
            return true; // port free
        };

        uint16_t socksPort = m_torSocksPort;
        uint16_t ctrlPort = m_torControlPort;
        QTimer *shutdownTimer = new QTimer(this);
        connect(shutdownTimer, &QTimer::timeout, this, [this, shutdownTimer, checkPort, socksPort, ctrlPort]() {
            if (checkPort(socksPort) && checkPort(ctrlPort)) {
                shutdownTimer->stop();
                shutdownTimer->deleteLater();
                updateTorStatus();
                ui->btnTor->setEnabled(true);
            }
        });
        shutdownTimer->start(200);
    } else {
        // Turn Tor ON
        m_torUserOff = false;
        startTorProcess();
    }
}

bool OverviewPage::extractTorBinary()
{
    QString torDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                     + "/libtycoin-tor-" + QString::number(QCoreApplication::applicationPid());
    QDir().mkpath(torDir);
    m_torExtractDir = torDir;

#ifdef Q_OS_WIN
    QStringList files = {"tor.exe"};
#else
    QStringList files = {"tor", "libssl.so.3", "libcrypto.so.3", "libevent-2.1.so.7"};
#endif

    for (const QString &fileName : files) {
        QString destPath = torDir + "/" + fileName;
        if (QFileInfo::exists(destPath)) continue;

        QFile resource(":/tor/" + fileName);
        if (!resource.open(QIODevice::ReadOnly)) {
            return false;
        }

        QFile outFile(destPath);
        if (!outFile.open(QIODevice::WriteOnly)) {
            return false;
        }
        outFile.write(resource.readAll());
        outFile.close();

        QFile::setPermissions(destPath,
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
            QFileDevice::ReadGroup | QFileDevice::ExeGroup |
            QFileDevice::ReadOther | QFileDevice::ExeOther);
    }

    return true;
}

bool OverviewPage::startTorProcess()
{
    if (m_torProcess && m_torProcess->state() == QProcess::Running) {
        return true;
    }

    if (!extractTorBinary()) {
        ui->btnTor->setText(tr("Tor: ERR"));
        ui->btnTor->setStyleSheet("QPushButton { background-color: #5f2d2d; color: white; font-weight: bold; }");
        return false;
    }

    // Find a free SOCKS/Control port pair for our own Tor instance
    // Scan from 9050 upward in steps of 2 (SOCKS=even, Control=odd)
    auto isPortFree = [](uint16_t port) -> bool {
        QTcpSocket t;
        t.connectToHost("127.0.0.1", port);
        if (t.waitForConnected(200)) {
            t.disconnectFromHost();
            return false;
        }
        return true;
    };

    bool portFound = false;
    uint16_t controlPort = 0;
    for (uint16_t p = 9050; p <= 65534; p += 2) {
        if (isPortFree(p) && isPortFree(p + 1)) {
            m_torSocksPort = p;
            controlPort = p + 1;
            portFound = true;
            break;
        }
    }
    if (!portFound) {
        ui->btnTor->setText(tr("Tor: ERR"));
        ui->btnTor->setStyleSheet("QPushButton { background-color: #5f2d2d; color: white; font-weight: bold; }");
        return false;
    }

    if (!m_torProcess) {
        m_torProcess = new QProcess(this);
        connect(m_torProcess, &QProcess::readyReadStandardOutput,
                this, &OverviewPage::onTorReadyRead);
        connect(m_torProcess, &QProcess::readyReadStandardError,
                this, &OverviewPage::onTorReadyRead);
        connect(m_torProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, &OverviewPage::onTorProcessFinished);
    }

#ifdef Q_OS_WIN
    QString torPath = m_torExtractDir + "/tor.exe";
#else
    QString torPath = m_torExtractDir + "/tor";
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    QString ldPath = env.value("LD_LIBRARY_PATH");
    if (!ldPath.isEmpty()) ldPath += ":";
    ldPath += m_torExtractDir;
    env.insert("LD_LIBRARY_PATH", ldPath);
    m_torProcess->setProcessEnvironment(env);
#endif

    m_torStarting = true;
    ui->btnTor->setText(tr("Tor: ..."));
    ui->btnTor->setStyleSheet("QPushButton { background-color: #5f5f2d; color: white; font-weight: bold; }");
    ui->btnTor->setEnabled(false);

    m_torControlPort = controlPort;

    m_torProcess->start(torPath, QStringList() << "--SocksPort" << QString::number(m_torSocksPort) << "--ControlPort" << QString::number(controlPort) << "--CookieAuthentication" << "1"
                                               << "--DataDirectory" << m_torExtractDir + "/data");

    if (!m_torProcess->waitForStarted(5000)) {
        m_torStarting = false;
        ui->btnTor->setEnabled(true);
        ui->btnTor->setText(tr("Tor: ERR"));
        ui->btnTor->setStyleSheet("QPushButton { background-color: #5f2d2d; color: white; font-weight: bold; }");
        return false;
    }

    return true;
}

void OverviewPage::disconnectClearnetPeers()
{
    if (!clientModel) return;

    interfaces::Node::NodesStats stats;
    clientModel->node().getNodesStats(stats);
    for (const auto& [nodeStats, fStateStats, stateStats] : stats) {
        if (nodeStats.m_network != NET_ONION) {
            clientModel->node().disconnectById(nodeStats.nodeid);
        }
    }
}

void OverviewPage::onTorReadyRead()
{
    if (!m_torProcess) return;

    QByteArray data = m_torProcess->readAllStandardOutput()
                    + m_torProcess->readAllStandardError();

    if (data.contains("Bootstrapped 100%")) {
        const CService torService = LookupNumeric("127.0.0.1", m_torSocksPort);
        const Proxy torProxy(torService);
        SetProxy(NET_IPV4, torProxy);
        SetProxy(NET_IPV6, torProxy);
        SetProxy(NET_ONION, torProxy);
        g_reachable_nets.RemoveAll();
        g_reachable_nets.Add(NET_ONION);
        m_torEnabled = true;
        m_torStarting = false;

        disconnectClearnetPeers();

        // Reconnect through Tor
        if (clientModel) {
            std::string result;
            RPCConsole::RPCExecuteCommandLine(
                clientModel->node(), result, "setnetworkactive false");
            RPCConsole::RPCExecuteCommandLine(
                clientModel->node(), result, "setnetworkactive true");
        }

        // Poll until TorController successfully registers the .onion
        // Each tick: check if .onion is in getnetworkinfo; if not, (re)create
        // TorController so it retries authentication with the cookie file
        if (m_onionTimer) {
            m_onionTimer->stop();
            m_onionTimer->deleteLater();
        }
        m_onionTimer = new QTimer(this);
        m_onionRetries = 0;
        connect(m_onionTimer, &QTimer::timeout, this, [this]() {
            // If Tor was turned off while waiting, stop checking
            if (!m_torEnabled) {
                m_onionTimer->stop();
                m_onionTimer->deleteLater();
                m_onionTimer = nullptr;
                return;
            }
            if (clientModel) {
                std::string result;
                if (RPCConsole::RPCExecuteCommandLine(
                        clientModel->node(), result, "getnetworkinfo") && result.find(".onion") != std::string::npos) {
                    // .onion registered, enable the button
                    m_onionTimer->stop();
                    m_onionTimer->deleteLater();
                    m_onionTimer = nullptr;
                    updateTorStatus();
                    ui->btnTor->setEnabled(true);
                    return;
                }

                // .onion not yet registered — (re)create TorController
                m_onionRetries++;
                if (m_onionRetries <= 1 || (m_onionRetries % 3 == 0)) {
                    node::NodeContext* ctx = clientModel->node().context();
                    if (ctx) {
                        CService onion_target = DefaultOnionServiceTarget(Params().GetDefaultPort());
                        std::string tor_control = strprintf("127.0.0.1:%d", m_torControlPort);
                        ctx->tor_controller.reset();
                        ctx->tor_controller = std::make_unique<TorController>(tor_control, onion_target);
                    }
                }
            }
        });
        m_onionTimer->start(2000);
    }
}

void OverviewPage::onTorProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    Q_UNUSED(exitCode);
    Q_UNUSED(exitStatus);

    // User deliberately turned Tor off — do nothing
    if (m_torUserOff) return;

    if (m_torStarting) {
        QByteArray err = m_torProcess ? m_torProcess->readAllStandardError() : QByteArray();

        if (err.contains("Address already in use") || err.contains("Could not bind")) {
            // Port conflict — try next available port
            m_torStarting = false;
            ui->btnTor->setEnabled(true);
            startTorProcess();
            return;
        } else {
            // Tor failed to start — show error, user can retry manually
            m_torEnabled = false;
            m_torStarting = false;
            ui->btnTor->setEnabled(true);
            updateTorStatus();
            return;
        }
    } else if (m_torEnabled) {
        // Tor crashed while active — restart automatically
        m_torEnabled = false;
        startTorProcess();
    }
}

void OverviewPage::stopTorProcess()
{
    if (m_torProcess && m_torProcess->state() != QProcess::NotRunning) {
        disconnect(m_torProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                   this, &OverviewPage::onTorProcessFinished);

        m_torProcess->kill();
        m_torProcess->waitForFinished(5000);

        // Drain leftover buffers so the next start reads fresh output
        m_torProcess->readAllStandardOutput();
        m_torProcess->readAllStandardError();

        connect(m_torProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, &OverviewPage::onTorProcessFinished);
    }
    m_torStarting = false;
}

void OverviewPage::updateTorStatus()
{
    if (m_torEnabled) {
        ui->btnTor->setText(tr("Tor: ON"));
        ui->btnTor->setStyleSheet("QPushButton { background-color: #2d5f2d; color: white; font-weight: bold; }");
    } else {
        ui->btnTor->setText(tr("Tor: OFF"));
        ui->btnTor->setStyleSheet("QPushButton { background-color: #5f2d2d; color: white; font-weight: bold; }");
    }
}

void OverviewPage::handleTransactionClicked(const QModelIndex &index)
{
    if(filter)
        Q_EMIT transactionClicked(filter->mapToSource(index));
}

void OverviewPage::setPrivacy(bool privacy)
{
    m_privacy = privacy;
    clientModel->getOptionsModel()->setOption(OptionsModel::OptionID::MaskValues, privacy);
    const auto& balances = walletModel->getCachedBalance();
    if (balances.balance != -1) {
        setBalance(balances);
    }

    ui->listTransactions->setVisible(!m_privacy);

    const QString status_tip = m_privacy ? tr("Privacy mode activated for the Overview tab. To unmask the values, uncheck Settings->Mask values.") : "";
    setStatusTip(status_tip);
    QStatusTipEvent event(status_tip);
    QApplication::sendEvent(this, &event);
}

OverviewPage::~OverviewPage()
{
    stopTorProcess();
    // Stop mining thread before destroying
    m_mining = false;
    if (m_miningThread.joinable()) {
        m_miningThread.join();
    }

    // Stop Stratum server and thread
    if (m_stratumServer) {
        QMetaObject::invokeMethod(m_stratumServer, "stopServer", Qt::BlockingQueuedConnection);
    }
    if (m_stratumThread) {
        m_stratumThread->quit();
        m_stratumThread->wait();
    }
    if (m_stratumServer) {
        delete m_stratumServer;
        m_stratumServer = nullptr;
    }

    delete ui;
}

void OverviewPage::setBalance(const interfaces::WalletBalances& balances)
{
    BitcoinUnit unit = walletModel->getOptionsModel()->getDisplayUnit();
    ui->labelBalance->setText(BitcoinUnits::formatWithPrivacy(unit, balances.balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
    ui->labelUnconfirmed->setText(BitcoinUnits::formatWithPrivacy(unit, balances.unconfirmed_balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
    ui->labelImmature->setText(BitcoinUnits::formatWithPrivacy(unit, balances.immature_balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
    ui->labelTotal->setText(BitcoinUnits::formatWithPrivacy(unit, balances.balance + balances.unconfirmed_balance + balances.immature_balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
    // only show immature (newly mined) balance if it's non-zero
    bool showImmature = balances.immature_balance != 0;

    ui->labelImmature->setVisible(showImmature);
    ui->labelImmatureText->setVisible(showImmature);
}

void OverviewPage::setClientModel(ClientModel *model)
{
    this->clientModel = model;
    if (model) {
        // Show warning, for example if this is a prerelease version
        connect(model, &ClientModel::alertsChanged, this, &OverviewPage::updateAlerts);
        updateAlerts(model->getStatusBarWarnings());

        connect(model->getOptionsModel(), &OptionsModel::fontForMoneyChanged, this, &OverviewPage::setMonospacedFont);
        setMonospacedFont(clientModel->getOptionsModel()->getFontForMoney());

        // Enable the mine button now that we have a client model
        ui->btnMine->setEnabled(true);

        // Start polling mining/network info
        if (miningInfoTimer) miningInfoTimer->start(3000);

        // Pass client model to Stratum server
        if (m_stratumServer) m_stratumServer->setClientModel(model);
    }
}

void OverviewPage::setWalletModel(WalletModel *model)
{
    this->walletModel = model;
    if(model && model->getOptionsModel())
    {
        // Set up transaction list
        filter.reset(new TransactionFilterProxy());
        filter->setSourceModel(model->getTransactionTableModel());
        filter->setDynamicSortFilter(true);
        filter->setSortRole(Qt::EditRole);
        filter->setShowInactive(false);
        filter->sort(TransactionTableModel::Date, Qt::DescendingOrder);

        ui->listTransactions->setModel(filter.get());
        ui->listTransactions->setModelColumn(TransactionTableModel::ToAddress);

        connect(filter.get(), &TransactionFilterProxy::rowsInserted, this, &OverviewPage::LimitTransactionRows);
        connect(filter.get(), &TransactionFilterProxy::rowsRemoved, this, &OverviewPage::LimitTransactionRows);
        connect(filter.get(), &TransactionFilterProxy::rowsMoved, this, &OverviewPage::LimitTransactionRows);
        LimitTransactionRows();
        // Keep up to date with wallet
        setBalance(model->getCachedBalance());
        connect(model, &WalletModel::balanceChanged, this, &OverviewPage::setBalance);

        connect(model->getOptionsModel(), &OptionsModel::displayUnitChanged, this, &OverviewPage::updateDisplayUnit);

        // Pass wallet model to Stratum server
        if (m_stratumServer) m_stratumServer->setWalletModel(model);
    }

    // update the display unit, to not use the default ("BTC")
    updateDisplayUnit();
}

void OverviewPage::changeEvent(QEvent* e)
{
    if (e->type() == QEvent::PaletteChange) {
        QIcon icon = m_platform_style->SingleColorIcon(QStringLiteral(":/icons/warning"));
        ui->labelTransactionsStatus->setIcon(icon);
        ui->labelWalletStatus->setIcon(icon);
    }

    QWidget::changeEvent(e);
}

// Only show most recent NUM_ITEMS rows
void OverviewPage::LimitTransactionRows()
{
    if (filter && ui->listTransactions && ui->listTransactions->model() && filter.get() == ui->listTransactions->model()) {
        for (int i = 0; i < filter->rowCount(); ++i) {
            ui->listTransactions->setRowHidden(i, i >= NUM_ITEMS);
        }
    }
}

void OverviewPage::updateDisplayUnit()
{
    if (walletModel && walletModel->getOptionsModel()) {
        const auto& balances = walletModel->getCachedBalance();
        if (balances.balance != -1) {
            setBalance(balances);
        }

        // Update txdelegate->unit with the current unit
        txdelegate->unit = walletModel->getOptionsModel()->getDisplayUnit();

        ui->listTransactions->update();
    }
}

void OverviewPage::updateAlerts(const QString &warnings)
{
    this->ui->labelAlerts->setVisible(!warnings.isEmpty());
    this->ui->labelAlerts->setText(warnings);
}

void OverviewPage::showOutOfSyncWarning(bool fShow)
{
    ui->labelWalletStatus->setVisible(fShow);
    ui->labelTransactionsStatus->setVisible(fShow);
}

void OverviewPage::setMonospacedFont(const QFont& f)
{
    ui->labelBalance->setFont(f);
    ui->labelUnconfirmed->setFont(f);
    ui->labelImmature->setFont(f);
    ui->labelTotal->setFont(f);
}
