#include "input/PinyinEngine.h"

#include <QCoreApplication>
#include <QFileInfo>

#include <cstdio>

int main(int argc, char *argv[]) {
	QCoreApplication application(argc, argv);
	if (argc != 3) {
		fprintf(stderr, "用法: %s <pinyin.tsv> <pinyin.index>\n", argv[0]);
		return 2;
	}

	svedit::PinyinEngine engine;
	QString error;
	const QString dictionary = QString::fromLocal8Bit(argv[1]);
	const QString cache = QString::fromLocal8Bit(argv[2]);
	if (!engine.loadDictionaryUncached(dictionary, &error)) {
		fprintf(stderr, "词库加载失败: %s\n", qPrintable(error));
		return 1;
	}
	if (!engine.saveIndexCache(cache, &error)) {
		fprintf(stderr, "索引缓存生成失败: %s\n", qPrintable(error));
		return 1;
	}
	printf("拼音索引缓存: %d 条, %lld bytes -> %s\n", engine.entryCount(),
		static_cast<long long>(QFileInfo(cache).size()), qPrintable(cache));
	return 0;
}
