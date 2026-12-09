// Copyright (c) 2026 The Libtycoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/hashrategraphwidget.h>
#include <qt/clientmodel.h>
#include <qt/rpcconsole.h>
#include <interfaces/node.h>

#include <QPainter>
#include <QPainterPath>
#include <QColor>
#include <QTimer>

#include <cmath>
#include <string>

#define XMARGIN 10
#define YMARGIN 10

HashrateGraphWidget::HashrateGraphWidget(QWidget* parent)
    : QWidget(parent),
      vSamples()
{
    timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &HashrateGraphWidget::updateHashrate);
}

void HashrateGraphWidget::setClientModel(ClientModel *model)
{
    clientModel = model;
    if (model) {
        clear();
    }
}

QString HashrateGraphWidget::formatHashrate(double hashesPerSec)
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

void HashrateGraphWidget::paintPath(QPainterPath &path, QQueue<float> &samples)
{
    int sampleCount = samples.size();
    if (sampleCount > 0) {
        int h = height() - YMARGIN * 2, w = width() - XMARGIN * 2;
        int x = XMARGIN + w;
        path.moveTo(x, YMARGIN + h);
        for (int i = 0; i < sampleCount; ++i) {
            x = XMARGIN + w - w * i / DESIRED_SAMPLES;
            int y = YMARGIN + h - (int)(h * samples.at(i) / fMax);
            path.lineTo(x, y);
        }
        path.lineTo(x, YMARGIN + h);
    }
}

void HashrateGraphWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);

    if (fMax <= 0.0f) {
        // Show "No data" text when no hashrate
        painter.setPen(Qt::gray);
        painter.drawText(rect(), Qt::AlignCenter, tr("Waiting for data..."));
        return;
    }

    QColor axisCol(Qt::gray);
    int h = height() - YMARGIN * 2;
    painter.setPen(axisCol);
    painter.drawLine(XMARGIN, YMARGIN + h, width() - XMARGIN, YMARGIN + h);

    // decide what order of magnitude we are
    int base = std::floor(std::log10((double)fMax));
    double val = std::pow(10.0, base);

    const float yMarginText = 2.0;

    // draw grid lines with hashrate labels
    painter.setPen(axisCol);
    painter.drawText(XMARGIN, YMARGIN + h - h * val / fMax - yMarginText,
                     formatHashrate(val));
    for (double y = val; y < fMax; y += val) {
        int yy = YMARGIN + h - h * y / fMax;
        painter.drawLine(XMARGIN, yy, width() - XMARGIN, yy);
    }
    if (fMax / val <= 3.0f) {
        axisCol = axisCol.darker();
        val = pow(10.0, base - 1);
        painter.setPen(axisCol);
        painter.drawText(XMARGIN, YMARGIN + h - h * val / fMax - yMarginText,
                         formatHashrate(val));
        int count = 1;
        for (double y = val; y < fMax; y += val, count++) {
            if (count % 10 == 0) continue;
            int yy = YMARGIN + h - h * y / fMax;
            painter.drawLine(XMARGIN, yy, width() - XMARGIN, yy);
        }
    }

    // Draw hashrate curve in cyan
    painter.setRenderHint(QPainter::Antialiasing);
    if (!vSamples.empty()) {
        QPainterPath p;
        paintPath(p, vSamples);
        painter.fillPath(p, QColor(0, 200, 255, 128));
        painter.setPen(QColor(0, 200, 255));
        painter.drawPath(p);
    }

    // Draw current hashrate value in top-right
    if (!vSamples.empty()) {
        painter.setPen(QColor(0, 200, 255));
        QFont font = painter.font();
        font.setPointSize(10);
        font.setBold(true);
        painter.setFont(font);
        painter.drawText(width() - 200, YMARGIN + 15,
                         tr("Network: ") + formatHashrate(vSamples.front()));
    }
}

void HashrateGraphWidget::updateHashrate()
{
    if (!clientModel) return;

    std::string result;
    if (RPCConsole::RPCExecuteCommandLine(clientModel->node(), result, "getnetworkhashps")) {
        double netHash = 0;
        try { netHash = std::stod(result); } catch (...) {}

        vSamples.push_front(static_cast<float>(netHash));
        while (vSamples.size() > DESIRED_SAMPLES) {
            vSamples.pop_back();
        }

        float tmax = 0.0f;
        for (const float f : vSamples) {
            if (f > tmax) tmax = f;
        }
        fMax = tmax;
    }
    update();
}

void HashrateGraphWidget::clear()
{
    vSamples.clear();
    fMax = 0.0f;
    timer->stop();
    timer->setInterval(SAMPLE_INTERVAL_MS);
    timer->start();
    update();
}
