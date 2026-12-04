#include "diagram/ElkLayoutBridge.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <quickjs.h>

#include <atomic>

namespace svedit::diagram {

namespace {

/// 把 JSON 文本作为 JS 字符串字面量转义（引号/反斜杠/换行/控制字符）。
QString jsStringLiteral(const QString &text) {
	QString out = QStringLiteral("\"");
	for (QChar ch : text) {
		const ushort u = ch.unicode();
		if (ch == QLatin1Char('\\') || ch == QLatin1Char('"'))
			out += QLatin1Char('\\') + ch;
		else if (ch == QLatin1Char('\n'))
			out += QStringLiteral("\\n");
		else if (ch == QLatin1Char('\r'))
			out += QStringLiteral("\\r");
		else if (ch == QLatin1Char('\t'))
			out += QStringLiteral("\\t");
		else if (u < 0x20)
			out += QStringLiteral("\\u%1").arg(u, 4, 16, QLatin1Char('0'));
		else
			out += ch;
	}
	out += QLatin1Char('"');
	return out;
}

QString exceptionText(JSContext *ctx) {
	JSValue exc = JS_GetException(ctx);
	const QString message = QString::fromUtf8(JS_ToCString(ctx, exc));
	JS_FreeValue(ctx, exc);
	return message;
}

/// 求值一段全局代码；异常时返回 false 并带出消息。
bool evalGlobal(JSContext *ctx, const QString &code, QString *error) {
	const QByteArray utf8 = code.toUtf8();
	JSValue result = JS_Eval(ctx, utf8.constData(), utf8.size(), "<elk>",
		JS_EVAL_TYPE_GLOBAL);
	if (JS_IsException(result)) {
		if (error)
			*error = exceptionText(ctx);
		JS_FreeValue(ctx, result);
		return false;
	}
	JS_FreeValue(ctx, result);
	return true;
}

/// 抽干 promise 任务队列；ELK 的计算在 then 回调里同步完成。
bool pumpJobs(JSRuntime *rt, QString *error) {
	for (int i = 0; i < 100000; ++i) {
		JSContext *ctx = nullptr;
		const int pending = JS_ExecutePendingJob(rt, &ctx);
		if (pending < 0) {
			if (error && ctx)
				*error = exceptionText(ctx);
			return false;
		}
		if (pending == 0)
			return true;
	}
	if (error)
		*error = QStringLiteral("ELK 任务队列未收敛");
	return false;
}

} // namespace

struct ElkLayoutEngine::Runtime {
	JSRuntime *rt = nullptr;
	JSContext *ctx = nullptr;
	bool elkLoaded = false;
	QString elkLoadedFrom;
	QString lastError;

	~Runtime() {
		if (ctx)
			JS_FreeContext(ctx);
		if (rt)
			JS_FreeRuntime(rt);
	}

	bool ensureContext(QString *error) {
		if (ctx)
			return true;
		rt = JS_NewRuntime();
		if (!rt) {
			if (error)
				*error = QStringLiteral("QuickJS 运行时创建失败");
			return false;
		}
		ctx = JS_NewContext(rt);
		if (!ctx) {
			*error = QStringLiteral("QuickJS 上下文创建失败");
			return false;
		}
		// elk.bundled.js 期望浏览器全局对象；在嵌入引擎里给它最小垫片。
		// setTimeout 同步执行：ELK 的 then 链会在任务队列抽干时完成。
		return evalGlobal(ctx, QStringLiteral(
			"var g = globalThis; g.window = g; g.self = g; g.global = g; g.$wnd = g;"
			"g.setTimeout = function (fn) { fn(); return 0; };"
			"g.clearTimeout = function () {};"
			"g.__logs = [];"
			"g.console = { log: function () { g.__logs.push(Array.prototype.map.call("
			"arguments, String).join(' ')); }, warn: function () {"
			"g.__logs.push(Array.prototype.map.call(arguments, String).join(' ')); },"
			"error: function () { g.__logs.push(Array.prototype.map.call("
			"arguments, String).join(' ')); }, info: function () {},"
			"debug: function () {}, trace: function () {} };"), error);
	}

	bool ensureElk(const QString &scriptPath, QString *error) {
		if (elkLoaded && elkLoadedFrom == scriptPath)
			return true;
		if (scriptPath.isEmpty()) {
			if (error)
				*error = QStringLiteral("未配置 ELK 脚本路径");
			return false;
		}
		QFile file(scriptPath);
		if (!file.open(QIODevice::ReadOnly)) {
			if (error)
				*error = QStringLiteral("无法读取 ELK 脚本: %1").arg(scriptPath);
			return false;
		}
		const QByteArray source = file.readAll();
		file.close();
		const QByteArray name = scriptPath.toUtf8();
		JSValue result = JS_Eval(ctx, source.constData(), source.size(),
			name.constData(), JS_EVAL_TYPE_GLOBAL);
		if (JS_IsException(result)) {
			if (error)
				*error = exceptionText(ctx);
			JS_FreeValue(ctx, result);
			return false;
		}
		JS_FreeValue(ctx, result);
		elkLoaded = true;
		elkLoadedFrom = scriptPath;
		return true;
	}
};

ElkLayoutEngine::Runtime &ElkLayoutEngine::runtime() {
	// GUI 线程专用：relayout 只在主线程触发；跨线程使用不受支持。
	static Runtime holder;
	return holder;
}

ElkEngineResult ElkLayoutEngine::run(const ElkEngineGraph &graph) {
	ElkEngineResult result;
	Runtime &rt = runtime();
	QString error;
	if (!rt.ensureContext(&error)) {
		result.error = error;
		return result;
	}
	if (!rt.ensureElk(m_scriptPath, &error)) {
		result.error = error;
		return result;
	}

	// ---- 图 → ELK JSON ----
	QJsonArray children;
	for (const ElkEngineNode &node : graph.nodes) {
		QJsonObject child;
		child.insert(QStringLiteral("id"), node.id);
		child.insert(QStringLiteral("width"), node.size.width());
		child.insert(QStringLiteral("height"), node.size.height());
		if (!node.ports.isEmpty()) {
			child.insert(QStringLiteral("portConstraints"),
				QStringLiteral("FIXED_SIDE"));
			QJsonArray portArray;
			for (const ElkEnginePort &port : node.ports) {
				QJsonObject portJson;
				portJson.insert(QStringLiteral("id"), port.id);
				portJson.insert(QStringLiteral("width"), 5);
				portJson.insert(QStringLiteral("height"), 5);
				portJson.insert(QStringLiteral("layoutOptions"),
					QJsonObject{{QStringLiteral("elk.port.side"), port.side}});
				portArray.append(portJson);
			}
			child.insert(QStringLiteral("ports"), portArray);
		}
		children.append(child);
	}
	QJsonArray edgeArray;
	for (const ElkEngineEdge &edge : graph.edges) {
		edgeArray.append(QJsonObject{
			{QStringLiteral("id"), edge.id},
			{QStringLiteral("sources"), QJsonArray{edge.source}},
			{QStringLiteral("targets"), QJsonArray{edge.target}}});
	}
	const QJsonObject graphJson{
		{QStringLiteral("id"), QStringLiteral("root")},
		{QStringLiteral("layoutOptions"),
			QJsonObject{
				{QStringLiteral("elk.algorithm"), QStringLiteral("layered")},
				{QStringLiteral("elk.direction"), QStringLiteral("RIGHT")},
				{QStringLiteral("elk.edgeRouting"), QStringLiteral("ORTHOGONAL")},
				{QStringLiteral("elk.layered.layering.strategy"),
					QStringLiteral("NETWORK_SIMPLEX")},
				{QStringLiteral("elk.layered.cycleBreaking.strategy"),
					QStringLiteral("GREEDY")},
					{QStringLiteral("elk.layered.crossingMinimization.strategy"),
						QStringLiteral("LAYER_SWEEP")},
					// 重心平局按稳定键破除：同一输入每次/每平台布局逐字节一致，
					// 是 re-layout 不洗牌与确定性测试的契约前提。
					{QStringLiteral("elk.layered.crossingMinimization.layerSweep.activeDeterministic"),
						true},
				{QStringLiteral("elk.layered.nodePlacement.strategy"),
					QStringLiteral("BRANDES_KOEPF")},
				{QStringLiteral("elk.layered.spacing.nodeNodeBetweenLayers"), 100},
				{QStringLiteral("elk.spacing.nodeNode"), 46},
				// 40 而非 24：路由距块面留出「条近缘最小距 20 + 条厚 8」的净空带，
				// 也是标题带避让的前提（见 docs/模块图目标风格规格.md §1）。
				{QStringLiteral("elk.spacing.edgeNode"), 40},
				{QStringLiteral("elk.padding"), QStringLiteral("[top=28,left=30,bottom=28,right=30]")},
				{QStringLiteral("elk.aspectRatio"), graph.aspectRatio},
				{QStringLiteral("elk.layered.wrapping.strategy"),
					graph.wrapping ? QStringLiteral("MULTI_EDGE")
						: QStringLiteral("OFF")},
				{QStringLiteral("elk.layered.wrapping.additionalEdgeSpacing"), 22},
				{QStringLiteral("elk.layered.wrapping.correctionFactor"), 1.0}}},
		{QStringLiteral("children"), children},
		{QStringLiteral("edges"), edgeArray}};
	const QByteArray graphText =
		QJsonDocument(graphJson).toJson(QJsonDocument::Compact);

	QElapsedTimer timer;
	timer.start();

	// ---- 提交图并执行 ----
	QString code = QStringLiteral(
		"globalThis.__graph = JSON.parse(%1);"
		"globalThis.__result = null;"
		"new ELK().layout(globalThis.__graph).then(function (r) {"
		"  globalThis.__result = JSON.stringify(r);"
		"}).catch(function (e) {"
		"  globalThis.__result = 'ERR:' + (e && e.message ? e.message : String(e));"
		"});").arg(jsStringLiteral(QString::fromUtf8(graphText)));
	if (!evalGlobal(rt.ctx, code, &error)) {
		result.error = QStringLiteral("ELK 提交失败: %1").arg(error);
		return result;
	}
	if (!pumpJobs(rt.rt, &error)) {
		result.error = QStringLiteral("ELK 执行失败: %1").arg(error);
		return result;
	}

	// ---- 读回结果 ----
	JSValue global = JS_GetGlobalObject(rt.ctx);
	JSValue value = JS_GetPropertyStr(rt.ctx, global, "__result");
	JS_FreeValue(rt.ctx, global);
	const QString resultText = QString::fromUtf8(JS_ToCString(rt.ctx, value));
	JS_FreeValue(rt.ctx, value);
	if (resultText.startsWith(QLatin1String("ERR:"))) {
		result.error = QStringLiteral("ELK 布局失败: %1").arg(resultText.mid(4));
		return result;
	}
	const QJsonDocument document = QJsonDocument::fromJson(resultText.toUtf8());
	if (!document.isObject()) {
		result.error = QStringLiteral("ELK 返回内容无法解析");
		return result;
	}
	const QJsonObject layout = document.object();
	const QJsonArray layoutNodes = layout.value(QStringLiteral("children")).toArray();
	for (const QJsonValue &node : layoutNodes) {
		const QJsonObject object = node.toObject();
		result.nodePositions.insert(object.value(QStringLiteral("id")).toString(),
			QPointF(object.value(QStringLiteral("x")).toDouble(),
				object.value(QStringLiteral("y")).toDouble()));
	}
	const QJsonArray layoutEdges = layout.value(QStringLiteral("edges")).toArray();
	for (const QJsonValue &edge : layoutEdges) {
		const QJsonObject object = edge.toObject();
		QVector<QPointF> points;
		for (const QJsonValue &section : object.value(QStringLiteral("sections")).toArray()) {
			const QJsonObject s = section.toObject();
			const QPointF start(s.value(QStringLiteral("startPoint")).toObject()
				.value(QStringLiteral("x")).toDouble(),
				s.value(QStringLiteral("startPoint")).toObject()
					.value(QStringLiteral("y")).toDouble());
			if (points.isEmpty() || points.last() != start)
				points.append(start);
			for (const QJsonValue &bend : s.value(QStringLiteral("bendPoints")).toArray()) {
				points.append(QPointF(bend.toObject().value(QStringLiteral("x")).toDouble(),
					bend.toObject().value(QStringLiteral("y")).toDouble()));
			}
			points.append(QPointF(s.value(QStringLiteral("endPoint")).toObject()
				.value(QStringLiteral("x")).toDouble(),
				s.value(QStringLiteral("endPoint")).toObject()
					.value(QStringLiteral("y")).toDouble()));
		}
		result.edgePaths.insert(object.value(QStringLiteral("id")).toString(), points);
	}
	result.elapsedMs = timer.elapsed();
	result.ok = true;
	return result;
}

} // namespace svedit::diagram
