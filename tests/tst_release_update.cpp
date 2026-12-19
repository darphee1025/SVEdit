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

private slots:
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
