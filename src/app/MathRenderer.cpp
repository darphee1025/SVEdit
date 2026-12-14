#include "app/MathRenderer.h"
#include <QCache>
#include <QElapsedTimer>
#include <QFile>
#include <QRegularExpression>
#include <lunasvg.h>
#include <quickjs.h>

static void initMathResources() { Q_INIT_RESOURCE(mathjax); }

namespace svedit {
namespace {
// GUI thread only. No file, network, module loader or host callbacks in this context.
class Engine {
	JSRuntime *runtime = JS_NewRuntime();
	JSContext *ctx = nullptr;
	JSValue function = JS_UNDEFINED;
	QElapsedTimer clock;
	int deadline = 3000;

public:
	QCache<QString, QImage> cache{16384};
	Engine() {
		initMathResources();
		if (!runtime)
			return;
		JS_SetMemoryLimit(runtime, 96 * 1024 * 1024);
		JS_SetMaxStackSize(runtime, 2 * 1024 * 1024);
		clock.start();
		JS_SetInterruptHandler(runtime, [](JSRuntime *, void *opaque) -> int {
			auto e = static_cast<Engine *>(opaque);
			return e->clock.elapsed() > e->deadline;
		}, this);
		ctx = JS_NewContext(runtime);
		QFile file(":/mathjax/tex-svg.js");
		if (!ctx || !file.open(QIODevice::ReadOnly))
			return;
		const QByteArray js = file.readAll() + "\n;globalThis.renderTex";
		function = JS_Eval(ctx, js.constData(), js.size(), "tex-svg.js", JS_EVAL_TYPE_GLOBAL);
	}
	~Engine() {
		if (ctx) {
			JS_FreeValue(ctx, function);
			JS_FreeContext(ctx);
		}
		if (runtime)
			JS_FreeRuntime(runtime);
	}
	QString convert(const QString &tex, bool display, QString &error) {
		if (!ctx || !JS_IsFunction(ctx, function)) {
			error = "公式引擎未能初始化";
			return {};
		}
		clock.restart();
		deadline = 300;
		const auto bytes = tex.toUtf8();
		JSValue args[] = {JS_NewStringLen(ctx, bytes.constData(), bytes.size()), JS_NewBool(ctx, display)};
		auto result = JS_Call(ctx, function, JS_UNDEFINED, 2, args);
		JS_FreeValue(ctx, args[0]);
		bool failed = JS_IsException(result);
		if (failed)
			result = JS_GetException(ctx);
		const char *value = JS_ToCString(ctx, result);
		QString text = value ? QString::fromUtf8(value) : QString();
		if (value)
			JS_FreeCString(ctx, value);
		JS_FreeValue(ctx, result);
		if (failed) {
			error = text.left(180);
			return {};
		}
		return text;
	}
};
}
QImage renderFormula(const QString &tex, bool display, QColor ink, QString &error) {
	static Engine engine;
	const auto key = ink.name() + (display ? "D" : "I") + tex;
	if (auto image = engine.cache.object(key))
		return *image;
	auto svg = engine.convert(tex, display, error);
	static const QRegularExpression bounds(R"rx(viewBox="[^"]*? ([\d.]+) ([\d.]+)")rx");
	const auto box = bounds.match(svg);
	double width = box.captured(1).toDouble(), height = box.captured(2).toDouble();
	if (!(width > 0 && height > 0) || svg.size() > 4000000 || svg.contains("data-mjx-error")) {
		if (error.isEmpty())
			error = "公式无效或过大";
		return {};
	}
	// MathJax uses 1000 SVG units per em. Rasterize at double resolution.
	double scale = qMin(display ? 0.044 : 0.038, qMin(2400.0 / width, 1200.0 / height));
	int w = qMax(1, int(width * scale + 0.5)), h = qMax(1, int(height * scale + 0.5));
	svg.replace("currentColor", ink.name());
	svg.replace(QRegularExpression(R"rx( (width|height)="[\d.]+ex")rx"), "");
	auto doc = lunasvg::Document::loadFromData(svg.toStdString());
	if (!doc)
		return {};
	auto bitmap = doc->renderToBitmap(w, h);
	if (!bitmap.data())
		return {};
	auto image = QImage(bitmap.data(), w, h, bitmap.stride(), QImage::Format_ARGB32_Premultiplied).copy();
	engine.cache.insert(key, new QImage(image), 1 + w * h / 256);
	return image;
}
}
