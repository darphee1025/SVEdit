// 按钮焦点圈抑制（见 src/app/ButtonFocusStyle.h）：
// 文字按钮上不画 PE_FrameFocusRect、CE_PushButton* 的 State_HasFocus 被清掉；
// 复选/单选/输入框与无控件的绘制请求照原样透传。
#include "app/ButtonFocusStyle.h"

#include <QtTest>

#include <QApplication>
#include <QCheckBox>
#include <QCommonStyle>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QStyleOptionButton>
#include <QStyleOptionFocusRect>
#include <QToolButton>

using namespace svedit;

namespace {

/// 记录基础样式收到的绘制请求，不真的画（避免依赖平台样式）。
class RecordingStyle : public QCommonStyle {
public:
	mutable QVector<int> primitives;
	mutable QVector<QPair<int, int>> controls; // <element, state>

	void drawPrimitive(PrimitiveElement element, const QStyleOption *,
		QPainter *, const QWidget *) const override {
		primitives.append(static_cast<int>(element));
	}
	void drawControl(ControlElement element, const QStyleOption *option,
		QPainter *, const QWidget *) const override {
		controls.append(qMakePair(static_cast<int>(element), static_cast<int>(option->state)));
	}
};

QStyleOptionFocusRect focusOption() {
	QStyleOptionFocusRect option;
	option.rect = QRect(0, 0, 48, 20);
	option.state = QStyle::State_Enabled | QStyle::State_HasFocus;
	return option;
}

QStyleOptionButton buttonOption() {
	QStyleOptionButton option;
	option.rect = QRect(0, 0, 48, 20);
	option.text = QStringLiteral("比较");
	option.state = QStyle::State_Enabled | QStyle::State_HasFocus;
	return option;
}

int focusRectCount(const RecordingStyle *style) {
	return style->primitives.count(static_cast<int>(QStyle::PE_FrameFocusRect));
}

} // namespace

class TestButtonFocusStyle : public QObject {
	Q_OBJECT

private slots:
	void pushAndToolButtonsSkipFocusRect();
	void otherWidgetsKeepFocusRect();
	void pushButtonControlDropsFocusState();
	void installIsQt6OnlyAndIdempotent();
};

void TestButtonFocusStyle::pushAndToolButtonsSkipFocusRect() {
	ButtonFocusRingSuppressStyle style(new RecordingStyle);
	auto *recording = static_cast<RecordingStyle *>(style.baseStyle());
	QPushButton push(QStringLiteral("比较"));
	QToolButton tool;
	tool.setText(QStringLiteral("交换"));
	QPixmap canvas(64, 32);
	QPainter painter(&canvas);
	const QStyleOptionFocusRect option = focusOption();

	style.drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, &push);
	style.drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, &tool);
	QCOMPARE(recording->primitives.size(), 0);

	// 非焦点图元照常透传，不能顺手把别的都吞掉。
	style.drawPrimitive(QStyle::PE_FrameLineEdit, &option, &painter, &push);
	QCOMPARE(recording->primitives.size(), 1);
	QCOMPARE(recording->primitives.last(), static_cast<int>(QStyle::PE_FrameLineEdit));
}

void TestButtonFocusStyle::otherWidgetsKeepFocusRect() {
	ButtonFocusRingSuppressStyle style(new RecordingStyle);
	auto *recording = static_cast<RecordingStyle *>(style.baseStyle());
	QCheckBox check(QStringLiteral("包含子目录"));
	QLineEdit edit(QStringLiteral("/tmp/x"));
	QPixmap canvas(64, 32);
	QPainter painter(&canvas);
	const QStyleOptionFocusRect option = focusOption();

	style.drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, &check);
	style.drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, &edit);
	style.drawPrimitive(QStyle::PE_FrameFocusRect, &option, &painter, nullptr);
	QCOMPARE(focusRectCount(recording), 3);
}

void TestButtonFocusStyle::pushButtonControlDropsFocusState() {
	ButtonFocusRingSuppressStyle style(new RecordingStyle);
	auto *recording = static_cast<RecordingStyle *>(style.baseStyle());
	QPushButton push(QStringLiteral("比较"));
	QLineEdit edit;
	QPixmap canvas(64, 32);
	QPainter painter(&canvas);
	const QStyleOptionButton option = buttonOption();

	style.drawControl(QStyle::CE_PushButton, &option, &painter, &push);
	style.drawControl(QStyle::CE_PushButtonBevel, &option, &painter, &push);
	QCOMPARE(recording->controls.size(), 2);
	for (const auto &call : recording->controls) {
		QVERIFY((call.second & static_cast<int>(QStyle::State_HasFocus)) == 0);
		// 其余状态位不能被顺手清掉。
		QVERIFY(call.second & static_cast<int>(QStyle::State_Enabled));
	}

	// 不是按钮的控件：原样透传，焦点状态保留。
	style.drawControl(QStyle::CE_PushButton, &option, &painter, &edit);
	QCOMPARE(recording->controls.size(), 3);
	QVERIFY(recording->controls.last().second & static_cast<int>(QStyle::State_HasFocus));
}

void TestButtonFocusStyle::installIsQt6OnlyAndIdempotent() {
	const bool installed = installButtonFocusRingSuppressStyle();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	QVERIFY(installed);
	QVERIFY(dynamic_cast<ButtonFocusRingSuppressStyle *>(QApplication::style()) != nullptr);
	// 再装一次不会套两层。
	QVERIFY(installButtonFocusRingSuppressStyle());
	QVERIFY(dynamic_cast<ButtonFocusRingSuppressStyle *>(QApplication::style()) != nullptr);
#else
	QVERIFY(!installed);
	QVERIFY(dynamic_cast<ButtonFocusRingSuppressStyle *>(QApplication::style()) == nullptr);
#endif
}

QTEST_MAIN(TestButtonFocusStyle)
#include "tst_button_focus_style.moc"
