// Copyright (c) 2026 The Libtycoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_HASHRATEGRAPHWIDGET_H
#define BITCOIN_QT_HASHRATEGRAPHWIDGET_H

#include <QWidget>
#include <QQueue>

class ClientModel;

QT_BEGIN_NAMESPACE
class QPaintEvent;
class QTimer;
QT_END_NAMESPACE

class HashrateGraphWidget : public QWidget
{
    Q_OBJECT

public:
    explicit HashrateGraphWidget(QWidget *parent = nullptr);
    void setClientModel(ClientModel *model);

protected:
    void paintEvent(QPaintEvent *) override;

public Q_SLOTS:
    void updateHashrate();
    void clear();

private:
    void paintPath(QPainterPath &path, QQueue<float> &samples);
    static QString formatHashrate(double hashesPerSec);

    QTimer* timer{nullptr};
    float fMax{0.0f};
    QQueue<float> vSamples;
    ClientModel* clientModel{nullptr};

    static const int DESIRED_SAMPLES = 800;
    static const int SAMPLE_INTERVAL_MS = 33000; // 33 seconds
};

#endif // BITCOIN_QT_HASHRATEGRAPHWIDGET_H
