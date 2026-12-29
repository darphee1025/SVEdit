#include "app/ReleaseUpdate.h"
#include "settings/AppSettings.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit;
using namespace svedit::updates;

class TestReleaseUpdate : public QObject {
	Q_OBJECT
	const QString tag = "v261219.10";
	const QByteArray data = "SVEdit test archive";
	QJsonObject asset(Package package) const {
		const auto name = packageName(package, tag);
		return {{"name", name}, {"state", "uploaded"}, {"size", int(data.size())},
			{"browser_download_url", "https://github.com/darphee1025/SVEdit/releases/download/" + tag + "/" + name},
			{"digest", "sha256:" + QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex())}};
	}
	QJsonObject release() const {
		return {{"tag_name", tag}, {"draft", false}, {"prerelease", false},
			{"published_at", "2026-12-19T12:00:00Z"}, {"body", "修复记录"},
			{"assets", QJsonArray{asset(Package::MacArm), asset(Package::Centos7)}}};
	}
	Release parse(const QJsonObject &o, const QString &current = "v261219.9",
		Package p = Package::MacArm) const {
		return parseLatest(QJsonDocument(o).toJson(), current, p);
	}

#ifdef Q_OS_MACOS
	static bool makeApp(const QString &root, const QByteArray &version, const QByteArray &id = "org.svedit.editor") {
		const auto contents = root + "/SVEdit.app/Contents";
		if (!QDir().mkpath(contents + "/MacOS")) return false;
		QFile plist(contents + "/Info.plist");
		if (!plist.open(QIODevice::WriteOnly)) return false;
		plist.write("<plist version=\"1.0\"><dict><key>CFBundleIdentifier</key><string>" +
			id + "</string></dict></plist>");
		QFile exe(contents + "/MacOS/SVEdit");
		return exe.open(QIODevice::WriteOnly) && exe.write(version) == version.size()
			&& exe.setPermissions(QFile::ReadOwner | QFile::ExeOwner);
	}
#endif
private slots:
#ifdef Q_OS_MACOS
	void macStableInstallAndRollback() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		const auto apps = root.filePath("Applications");
		const auto personal = root.filePath("Home/Applications");
		const auto legacy = root.filePath("Home/SVEdit-v261220.2-ABC123");
		QVERIFY(QDir().mkpath(apps));
		QVERIFY(makeApp(legacy, "legacy"));
		QCOMPARE(macInstallDirectory(legacy + "/SVEdit.app/Contents/MacOS", apps, personal), apps);
		const auto path = QDir(apps).filePath(entryPoint(Package::MacArm));
		for (const QByteArray version : {"first", "second", "fail"}) {
			QTemporaryDir stage(apps + "/.svedit-update-XXXXXX");
			QVERIFY(stage.isValid());
			QVERIFY(makeApp(stage.path(), version));
			QByteArray started;
			const auto error = installMacApp(stage, [&](const QString &exe) {
				QFile file(exe);
				if (exe != path || !file.open(QIODevice::ReadOnly)) return false;
				started = file.readAll();
				return version != "fail";
			});
			QCOMPARE(started, version);
			QCOMPARE(error.isEmpty(), version != "fail");
		}
		QFile file(path);
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), QByteArray("second"));
		QCOMPARE(QDir(apps).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot),
			QStringList{"SVEdit.app"});
		QVERIFY(QFileInfo::exists(QDir(legacy).filePath(entryPoint(Package::MacArm))));
		QVERIFY(makeApp(personal, "personal"));
		QCOMPARE(macInstallDirectory(personal + "/SVEdit.app/Contents/MacOS", apps, personal), personal);
	}

	void macRefusesForeignAppAndLinks() {
		QTemporaryDir root;
		QVERIFY(root.isValid());
		QTemporaryDir stage(root.filePath(".svedit-update-XXXXXX"));
		QVERIFY(stage.isValid());
		QVERIFY(makeApp(stage.path(), "new"));
		QVERIFY(makeApp(root.path(), "keep", "org.other.app"));
		bool launched = false;
		auto start = [&](const QString &) { launched = true; return true; };
		QVERIFY(!installMacApp(stage, start).isEmpty());
		QVERIFY(QDir(root.path()).rename("SVEdit.app", "Other.app"));
		QVERIFY(QFile::link(root.filePath("Other.app"), root.filePath("SVEdit.app")));
		QVERIFY(!installMacApp(stage, start).isEmpty());
		QVERIFY(!launched);
		QVERIFY(QFileInfo(root.filePath("SVEdit.app")).isSymLink());
	}
#endif
	void offlineByDefault() {
		QTemporaryDir dir;
		SettingsStore store(dir.filePath("settings.json"));
		AppSettings settings;
		QVERIFY(!settings.autoCheckUpdates);
		QVERIFY(!store.load().autoCheckUpdates);
		settings.autoCheckUpdates = true;
		QVERIFY(store.save(settings));
		QVERIFY(store.load().autoCheckUpdates);
		QVERIFY(store.save(AppSettings()));
		QVERIFY(!store.load().autoCheckUpdates);
	}
	void releaseOnlyAndNumericOrdering() {
		QVERIFY(parse(release()).available());
		QVERIFY(!parse(release(), tag).available());
		QVERIFY(!parse(release(), "v261220.0").available());
		QVERIFY(!parse(release(), "dev").available());
		for (auto key : {"draft", "prerelease"}) {
			auto r = release();
			r[key] = true;
			QVERIFY(!parse(r).available());
		}
		for (auto bad : {"v261219.11-rc", "main", "v261332.1", "v261219.10/../bad"}) {
			auto r = release();
			r["tag_name"] = bad;
			QVERIFY(!parse(r).error.isEmpty());
		}
		QVERIFY(!parse({}).error.isEmpty());
	}
	void matchesOnlyExactPlatform() {
		QCOMPARE(parse(release()).name, QString("SVEdit-v261219.10-macOS-arm64.zip"));
		QCOMPARE(parse(release(), "v261218.1", Package::Centos7).name,
			QString("svedit-centos7-v261219.10.tar.gz"));
		for (auto kind : {Package::Deepin25, Package::Deb, Package::Windows, Package::Unsupported})
			QVERIFY(!parse(release(), "v261218.1", kind).available());
		auto r = release();
		r["assets"] = QJsonArray{asset(Package::Deb), asset(Package::Windows)};
		QVERIFY(parse(r, "v261218.1", Package::Deb).available());
		QVERIFY(!parse(r, "v261218.1", Package::Deepin25).available());
		QVERIFY(parse(r, "v261218.1", Package::Windows).available());
	}
	void rejectsUntrustedOrIncompleteAssets() {
		auto r = release();
		auto valid = asset(Package::MacArm);
		r["assets"] = QJsonArray{valid, valid};
		QVERIFY(!parse(r).available());
		for (auto key : {"digest", "state", "browser_download_url", "size", "name"}) {
			auto a = valid;
			a[key] = "https://example.invalid/file";
			r["assets"] = QJsonArray{a};
			QVERIFY(!parse(r).available());
		}
	}
	void checksLengthAndDigest() {
		QTemporaryDir dir;
		QFile file(dir.filePath("update.zip"));
		const auto r = parse(release());
		for (auto bytes : {data, data.left(3), QByteArray(data.size(), 'x')}) {
			QVERIFY(file.open(QIODevice::WriteOnly));
			QCOMPARE(file.write(bytes), qint64(bytes.size()));
			file.close();
			QCOMPARE(verifyFile(file.fileName(), r), bytes == data);
		}
	}
};

QTEST_GUILESS_MAIN(TestReleaseUpdate)
#include "tst_release_update.moc"
