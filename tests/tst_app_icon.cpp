// 应用图标验收：随包多尺寸 PNG 齐全，QIcon 可按尺寸取图，主窗口带上图标。
#include "app/MainWindow.h"
#include "resources/AppIcon.h"
#include "resources/ResourcePaths.h"

#include <QFileInfo>
#include <QIcon>
#include <QPixmap>
#include <QtTest>

using svedit::AppIcon;
using svedit::MainWindow;
using svedit::ResourcePaths;

class TestAppIcon : public QObject {
	Q_OBJECT

private slots:
	void sizesAreBundled() {
		QVERIFY2(!ResourcePaths::root().isEmpty(), "资源根目录未找到");
		for (int size : {16, 24, 32, 48, 64, 128, 256, 512}) {
			const QString path = AppIcon::file(size);
			QVERIFY2(!path.isEmpty(),
				qPrintable(QStringLiteral("缺少 %1px 图标").arg(size)));
			QVERIFY2(QFileInfo::exists(path), qPrintable(path));
		}
	}

	void iconProvidesRequestedSizes() {
		const QIcon icon = AppIcon::icon();
		QVERIFY(!icon.isNull());
		for (int size : {16, 32, 48, 64}) {
			const QPixmap pixmap = icon.pixmap(QSize(size, size));
			QVERIFY2(!pixmap.isNull(),
				qPrintable(QStringLiteral("QIcon 取不到 %1px").arg(size)));
		}
	}

	void mainWindowCarriesIcon() {
		MainWindow window;
		QVERIFY(!window.windowIcon().isNull());
	}
};

QTEST_MAIN(TestAppIcon)
#include "tst_app_icon.moc"
