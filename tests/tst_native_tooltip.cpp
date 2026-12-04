#include "app/MainWindow.h"
#include "settings/AppSettings.h"
#include <QApplication>
#include <QImage>
#include <QTemporaryDir>
#include <QTest>
#include <QToolTip>
using namespace svedit;
class TestNativeTooltip : public QObject {
	Q_OBJECT
private slots:
 void nativeTooltipBecomesOpaque() {
  QTemporaryDir dir; QVERIFY(dir.isValid());
  const QString state = QDir(dir.path()).filePath("state"); QVERIFY(QDir().mkpath(state));
  qputenv("SVEDIT_STATE_DIR", state.toLocal8Bit());
  AppSettings s; s.theme = "sepia"; SettingsStore(QDir(state).filePath("settings.json")).save(s);
  MainWindow w; w.setRestoreOnStartup(false); w.show(); QTest::qWait(100);
  QToolTip::showText(w.mapToGlobal(QPoint(100,100)), "TOOLTIP 背景测试", &w);
  QTest::qWait(250);
  QWidget *tip=nullptr;
  for (QWidget *top : QApplication::topLevelWidgets())
   if (top->isVisible() && top->windowType()==Qt::ToolTip && top->metaObject()->className()==QLatin1String("QTipLabel")) tip=top;
  QVERIFY(tip);
  QVERIFY(!tip->testAttribute(Qt::WA_TranslucentBackground));
  const QImage image = tip->grab().toImage().convertToFormat(QImage::Format_ARGB32);
  QCOMPARE(image.pixelColor(image.width() / 2, image.height() / 2).alpha(), 255);
 }
};
QTEST_MAIN(TestNativeTooltip)
#include "tst_native_tooltip.moc"
