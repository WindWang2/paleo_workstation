// 层：测试壳
// tests/l2_seismic_display_fixture.h — L2 共享夹具：真实 SEG-Y 写入器、编排器终态
// 观察器与「真实主剖面 + 生产适配器 + 生产编排」的宿主夹具。
//
// SEG-Y 按 rev1 大端格式 5（IEEE float32）逐道写出：非连续 IL/XL 线号表、道头
// 109–110（0 基 108）非零记录延迟、整道零样、局部 NaN 样——四类真实数据特征都在
// 同一体内，原生取片通道（SeismicTaskService → startDataPlane）必须原样接管。
#pragma once
#include "domain/seismic/sgyvolume.h"
#include "services/agentseismicdisplayaccess.h"
#include "services/paleotaskservice.h"
#include "services/seismictaskservice.h"
#include "ui/agentseismicdisplayadapter.h"
#include "ui/seismicsection/seismicsection_agentdisplay.h"
#include "ui/seismicsection/seismicsectiondockwidget.h"
#include "workflow/agentseismicdisplay.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>

namespace sd = paleo::agent::seismicdisplay;
using AgentDisplay = seismic::SeismicSectionAgentDisplay;

namespace l2_fixture
{

// ---- 真实 SEG-Y ----
struct SegySpec
{
    QVector<int> inlines{1000, 1003, 1007, 1012, 1018}; // 步长 3/4/5/6 非均匀
    QVector<int> xlines{2000, 2002, 2005, 2009};        // 步长 2/3/4
    int ns = 64;
    int dtUs = 2000;
    int delayMs = 100;      // 道头 109–110：首样 TWT = 100 ms（非零首样）
    int zeroTraceColumn = 1; // 该 xline 列整道为零样
    int nanTraceColumn = 3;  // 该 xline 列样点 [10,14) 为 NaN
};

inline bool writeSegy(const QString &path, const SegySpec &spec = SegySpec{})
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const auto put16 = [](QByteArray &buf, int at, qint16 v) {
        buf[at] = char(quint8(v >> 8));
        buf[at + 1] = char(quint8(v));
    };
    const auto put32 = [](QByteArray &buf, int at, qint32 v) {
        buf[at] = char(quint8(v >> 24));
        buf[at + 1] = char(quint8(v >> 16));
        buf[at + 2] = char(quint8(v >> 8));
        buf[at + 3] = char(quint8(v));
    };
    file.write(QByteArray(3200, ' '));
    QByteArray binHdr(400, '\0');
    put16(binHdr, 12, qint16(spec.xlines.size()));
    put16(binHdr, 16, qint16(spec.dtUs));
    put16(binHdr, 20, qint16(spec.ns));
    put16(binHdr, 24, 5); // 格式 5：IEEE float32
    file.write(binHdr);
    const int nx = int(spec.xlines.size());
    for (int i = 0; i < spec.inlines.size(); ++i) {
        for (int j = 0; j < nx; ++j) {
            QByteArray trHdr(240, '\0');
            put32(trHdr, 0, i * nx + j + 1);
            put32(trHdr, 188, spec.inlines.at(i)); // INLINE_3D
            put32(trHdr, 192, spec.xlines.at(j));  // CROSSLINE_3D
            put16(trHdr, 108, qint16(spec.delayMs)); // 记录延迟
            put16(trHdr, 114, qint16(spec.ns));
            put16(trHdr, 116, qint16(spec.dtUs));
            file.write(trHdr);
            QByteArray samples(size_t(spec.ns) * 4, '\0');
            for (int k = 0; k < spec.ns; ++k) {
                float val = 0.0f;
                if (j != spec.zeroTraceColumn)
                    val = 0.25f * float(j + 1) * std::sin(0.21f * float(k) + 0.7f * float(i));
                if (j == spec.nanTraceColumn && k >= 10 && k < 14)
                    val = std::numeric_limits<float>::quiet_NaN();
                quint32 bits;
                std::memcpy(&bits, &val, 4);
                bits = qToBigEndian(bits);
                std::memcpy(samples.data() + std::size_t(k) * 4, &bits, 4);
            }
            file.write(samples);
        }
    }
    file.close();
    return QFileInfo(path).size() > 3600;
}

// ---- 编排器终态观察器（回调只写共享状态；迟到/重复回调由 deliveries() 抓住）----
struct OutcomeState
{
    bool delivered = false;
    bool ok = false;
    int deliveries = 0;
    QJsonObject payload;
};

struct Outcome
{
    std::shared_ptr<OutcomeState> state = std::make_shared<OutcomeState>();
    bool delivered() const { return state->delivered; }
    bool ok() const { return state->ok; }
    int deliveries() const { return state->deliveries; }
    const QJsonObject &payload() const { return state->payload; }
    QString code() const { return state->payload.value(QStringLiteral("code")).toString(); }
    QString status() const { return state->payload.value(QStringLiteral("status")).toString(); }
    QString string(const QString &key) const {
        return state->payload.value(key).toString();
    }
};

inline void request(sd::AgentSeismicDisplay &display, const QString &name, const QJsonObject &args,
                    const Outcome &outcome)
{
    const std::shared_ptr<OutcomeState> state = outcome.state;
    display.run(name, args, [state](bool ok, const QJsonObject &payload) {
        ++state->deliveries;
        state->delivered = true;
        state->ok = ok;
        state->payload = payload;
    });
}

// QTRY 宏内含 return，不能落在非 void 函数里——手动泵事件循环等待终态。
inline bool waitDelivered(const Outcome &outcome, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (!outcome.delivered() && clock.elapsed() < timeoutMs)
        QTest::qWait(10);
    return outcome.delivered();
}

inline Outcome runDisplay(sd::AgentSeismicDisplay &display, const QString &name,
                          const QJsonObject &args, int timeoutMs = 8000)
{
    Outcome outcome;
    request(display, name, args, outcome);
    waitDelivered(outcome, timeoutMs);
    return outcome;
}

// 服务任务静默等待（同 tst_seismic_sectionui 口径）。
inline bool waitFor(const std::function<bool()> &done, int timeoutMs = 15000)
{
    QElapsedTimer clock;
    clock.start();
    while (!done()) {
        if (clock.elapsed() > timeoutMs)
            return false;
        QApplication::processEvents(QEventLoop::AllEvents, 20);
        QTest::qSleep(5);
    }
    return true;
}

inline QString tool(const char *name) { return QString::fromLatin1(name); }

inline QString compact(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

// ---- 宿主夹具：真实 SEG-Y + 真实任务服务 + 真实主剖面 dock + 生产适配器 + 生产编排 ----
struct NativeHost
{
    QTemporaryDir tmp;
    QString segy, error;
    PaleoTaskService tasks;
    seismic::SeismicTaskService svc{&tasks, seismic::SeismicTaskService::kMaxConcurrentTasks};
    seismic::SeismicSectionDockWidget dock;
    ::AgentSeismicDisplayAdapter adapter{&dock};
    sd::AgentSeismicDisplay display;
    QSignalSpy extracted{&dock, &seismic::SeismicSectionDockWidget::sectionExtractionFinished};
    SegySpec spec;

    NativeHost() { display.setAccess(&adapter, &adapter); }

    seismic::SeismicSectionCanvas *canvas() const { return dock.canvas(); }
    AgentDisplay *agent() const { return dock.agentDisplay(); }

    bool open(const SegySpec &withSpec = SegySpec{}, const char *assetId = "ast-l2-seismic",
              const char *versionId = "ver-l2-seismic-raw")
    {
        spec = withSpec;
        segy = tmp.filePath(QStringLiteral("l2.sgy"));
        if (!writeSegy(segy, spec)) {
            error = QStringLiteral("cannot write SEG-Y");
            return false;
        }
        seismic::SgyVolume volume;
        std::string why;
        if (!volume.Load(segy.toStdString(), why)) {
            error = QString::fromStdString(why);
            return false;
        }
        dock.resize(900, 650);
        dock.show();
        if (!QTest::qWaitForWindowExposed(&dock)) {
            error = QStringLiteral("dock window never exposed");
            return false;
        }
        dock.setTaskService(&svc);
        dock.setVolume(std::make_shared<seismic::SgyVolume>(std::move(volume)));
        if (!waitFor([&] { return !extracted.isEmpty(); })) {
            error = QStringLiteral("initial slice never finished");
            return false;
        }
        if (assetId && versionId)
            agent()->bindSource(QString::fromLatin1(assetId), QString::fromLatin1(versionId));
        return true;
    }

    // 经生产编排器执行一个工具调用（合同校验 → Access → 回执）。
    Outcome call(const QString &name, const QJsonObject &args, int timeoutMs = 8000)
    {
        return runDisplay(display, name, args, timeoutMs);
    }

    Outcome list(const QJsonObject &extra = QJsonObject())
    {
        return call(tool(sd::kViewListTool), extra);
    }

    QString viewRef() { return list().payload().value(QStringLiteral("views")).toArray().first().toObject().value(QStringLiteral("view_ref")).toString(); }

    // 便捷：list → get，返回 get 回执（view_ref/content_ref/state_token 都在其内）。
    Outcome get(const QJsonObject &extra = QJsonObject())
    {
        QJsonObject args{{QStringLiteral("view_ref"), viewRef()}};
        for (auto it = extra.constBegin(); it != extra.constEnd(); ++it)
            args.insert(it.key(), it.value());
        return call(tool(sd::kViewGetTool), args);
    }

    // 修改类工具的三件套 + 可选字段。
    static QJsonObject mutateArgs(const Outcome &get, QJsonObject fields = QJsonObject())
    {
        const QJsonObject view = get.payload().value(QStringLiteral("view")).toObject();
        fields.insert(QStringLiteral("view_ref"), view.value(QStringLiteral("view_ref")).toString());
        fields.insert(QStringLiteral("content_ref"), view.value(QStringLiteral("content_ref")).toString());
        fields.insert(QStringLiteral("state_token"), get.payload().value(QStringLiteral("state_token")).toString());
        return fields;
    }

    QJsonObject selectArgs(const Outcome &get, const QString &axis, int line) const
    {
        return QJsonObject{{QStringLiteral("view_ref"), get.payload().value(QStringLiteral("view")).toObject().value(QStringLiteral("view_ref")).toString()},
                           {QStringLiteral("state_token"), get.payload().value(QStringLiteral("state_token")).toString()},
                           {QStringLiteral("axis"), axis},
                           {QStringLiteral("line_number"), line}};
    }
};

} // namespace l2_fixture
