// 输入法路由探针：在真实桌面会话里测量"系统输入法是否把按键让给控件"，
// 用于确认内置输入（目标计划 R15）在该系统上的可用条件。跨系统交付前需在
// CentOS 7.9 / Rocky / deepin 上分别跑一次，结论会随输入法框架与 Qt 版本变化。
//
// 构建（Qt6）：g++ -std=c++17 -fPIC probe.cpp -o probe $(pkg-config --cflags --libs Qt6Widgets)
// 构建（Qt5）：g++ -std=c++17 -fPIC probe.cpp -o probe $(pkg-config --cflags --libs Qt5Widgets)
// 运行：bash run.sh（需要 DISPLAY、xdotool、ImageMagick 的 import）
#include <QApplication>
#include <QEvent>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <cstdio>

namespace {

void logLine(const QString &s) {
	fprintf(stderr, "%s\n", qUtf8Printable(s));
	fflush(stderr);
}

/// 记录 QKeyEvent 是否真的进入了 Qt 对象树（区分"输入法吃掉"与"控件自己忽略"）。
class TreeWatcher : public QObject {
public:
	bool eventFilter(QObject *watched, QEvent *event) override {
		const QString name = watched->objectName().isEmpty()
			? QString::fromLatin1(watched->metaObject()->className()) : watched->objectName();
		if (event->type() == QEvent::KeyPress) {
			auto *k = static_cast<QKeyEvent *>(event);
			if (!k->text().isEmpty() && k->text().at(0).isLetter())
				logLine(QStringLiteral("REACH  原始按键 -> %1  text=%2").arg(name, k->text()));
		} else if (event->type() == QEvent::InputMethod) {
			auto *im = static_cast<QInputMethodEvent *>(event);
			logLine(QStringLiteral("REACH  输入法事件 -> %1  commit=%2 preedit=%3")
				.arg(name, im->commitString(), im->preeditString()));
		}
		return QObject::eventFilter(watched, event);
	}
};

class Probe : public QLineEdit {
public:
	enum RuntimeSwitch { NoSwitch, EnableHidden, DisableHidden };

	Probe(const QString &name, const QString &desc, RuntimeSwitch sw = NoSwitch)
		: QLineEdit(), m_name(name), m_desc(desc), m_switch(sw) {
		setObjectName(name);
		setPlaceholderText(QStringLiteral("%1  %2").arg(name, desc));
	}

	QString label() const { return m_name; }
	QString description() const { return m_desc; }

protected:
	void focusInEvent(QFocusEvent *event) override {
		logLine(QStringLiteral("FOCUS %1  (%2) hints=0x%3 echo=%4 wa_inputmethod=%5")
			.arg(m_name, m_desc)
			.arg(inputMethodHints(), 0, 16)
			.arg(echoMode())
			.arg(testAttribute(Qt::WA_InputMethodEnabled) ? 1 : 0));
		if (m_switch == EnableHidden) {
			setInputMethodHints(Qt::ImhHiddenText);
			QGuiApplication::inputMethod()->update(Qt::ImHints);
			logLine(QStringLiteral("SWITCH %1 -> ImhHiddenText（运行时让输入法让路）").arg(m_name));
		} else if (m_switch == DisableHidden) {
			setInputMethodHints(Qt::ImhNone);
			QGuiApplication::inputMethod()->update(Qt::ImHints);
			logLine(QStringLiteral("SWITCH %1 -> ImhNone（运行时交还输入法）").arg(m_name));
		}
		QLineEdit::focusInEvent(event);
	}

private:
	QString m_name;
	QString m_desc;
	QString m_firstRawKey;
	RuntimeSwitch m_switch = NoSwitch;
};

} // namespace

int main(int argc, char *argv[]) {
	QApplication app(argc, argv);
	static TreeWatcher watcher;
	app.installEventFilter(&watcher);

	logLine(QStringLiteral("== 环境 == QT_IM_MODULE=%1 GTK_IM_MODULE=%2 XMODIFIERS=%3 platform=%4 Qt=%5")
		.arg(qEnvironmentVariable("QT_IM_MODULE"), qEnvironmentVariable("GTK_IM_MODULE"),
			qEnvironmentVariable("XMODIFIERS"), app.platformName(), QString::fromLatin1(qVersion())));

	QWidget window;
	window.setObjectName(QStringLiteral("SVEDIT-IME-PROBE"));
	window.setWindowTitle(QStringLiteral("SVEDIT-IME-PROBE"));
	auto *layout = new QVBoxLayout(&window);

	QList<Probe *> fields;
	fields << new Probe(QStringLiteral("p1_baseline"), QStringLiteral("默认（系统输入法可用）"));
	auto *noIme = new Probe(QStringLiteral("p2_wa_false"), QStringLiteral("仅 WA_InputMethodEnabled=false"));
	noIme->setAttribute(Qt::WA_InputMethodEnabled, false);
	fields << noIme;
	auto *latin = new Probe(QStringLiteral("p3_latin_only"), QStringLiteral("仅 ImhLatinOnly"));
	latin->setInputMethodHints(Qt::ImhLatinOnly);
	fields << latin;
	auto *hidden = new Probe(QStringLiteral("p4_hidden"), QStringLiteral("ImhHiddenText（回显仍为 Normal）"));
	hidden->setInputMethodHints(Qt::ImhHiddenText);
	fields << hidden;
	auto *both = new Probe(QStringLiteral("p5_hidden_wa_false"), QStringLiteral("ImhHiddenText + WA=false（产品采用）"));
	both->setInputMethodHints(Qt::ImhHiddenText);
	both->setAttribute(Qt::WA_InputMethodEnabled, false);
	fields << both;
	fields << new Probe(QStringLiteral("p6_runtime_on"), QStringLiteral("聚焦时运行时置 ImhHiddenText"), Probe::EnableHidden);
	auto *runtimeOff = new Probe(QStringLiteral("p7_runtime_off"), QStringLiteral("聚焦时运行时清 ImhHiddenText"),
		Probe::DisableHidden);
	runtimeOff->setInputMethodHints(Qt::ImhHiddenText);
	fields << runtimeOff;

	for (Probe *f : fields)
		layout->addWidget(f);
	layout->addWidget(new QLabel(QStringLiteral("每格键入 nihao + Space，观察原始按键是否到达控件")));

	auto dump = [&]() {
		logLine(QStringLiteral("== 结果（text / 是否可见明文）=="));
		for (Probe *f : fields) {
			const bool masked = f->echoMode() != QLineEdit::Normal;
			logLine(QStringLiteral("RESULT %1  text=[%2] masked=%3 hints=0x%4 wa_inputmethod=%5")
				.arg(f->objectName(), f->text())
				.arg(masked ? 1 : 0)
				.arg(f->inputMethodHints(), 0, 16)
				.arg(f->testAttribute(Qt::WA_InputMethodEnabled) ? 1 : 0));
		}
	};
	dump();

	QTimer *timer = new QTimer(&window);
	QObject::connect(timer, &QTimer::timeout, [&]() { dump(); });
	timer->start(2500);

	window.resize(700, 480);
	window.show();
	QTimer::singleShot(180000, &app, &QApplication::quit);
	return QApplication::exec();
}
