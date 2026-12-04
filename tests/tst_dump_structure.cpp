#include "dump/DumpStructure.h"

#include <QtTest>

using namespace svedit::dump;

namespace {

QString flatSample() {
	return QStringLiteral(
		"// Struct : Dump_Demo_Tag\n"
		"//   Field 0 : Frameidx : HHHHHHHH (32-bits)\n"
		"//   Field 1 : Cmdtype : H (1-bit)\n"
		"//   Field 2 : Wxdata (unsigned short int) :\n"
		"//     Field 0 : Wxdata[0] : HHHHHHHH (16-bits)\n"
		"//     Field 1 : Wxdata[1] : HHHHHHHH (16-bits)\n"
		"\n"
		"XXXXXXXX 1 XXXX XXXX @00000000 Codec: AV1Dec, FrameIdx: 0;\n"
		"00000001 0 01f2 01f3 @00000016 Codec: AV1Dec;\n");
}

QString unionSample() {
	return QStringLiteral(
		"// Struct : Dump_U_Tag\n"
		"//   Field 0 : Cmdtype : H (4-bits)\n"
		"//   Field 1 : unnamed (union) :\n"
		"//     Union field 0 : Mbsync (struct Dump_U_Mbsync_Tag) :\n"
		"//       Field 0 : Frameidx : HHHHHHHH (32-bits)\n"
		"//       Field 1 : Cmdtype : H (1-bit)\n"
		"//       Field 2 : Isend : H (1-bit)\n"
		"//     Union field 1 : Mbstripe (struct Dump_U_Mbstripe_Tag) :\n"
		"//       Field 0 : Frameidx : HHHHHHHH (32-bits)\n"
		"//       Field 1 : Cmdtype : H (1-bit)\n"
		"//       Field 2 : Chidx : H (1-bit)\n"
		"//     Union field 2 : Mbinfo (struct Dump_U_Mbinfo_Tag) :\n"
		"//       Field 0 : Frameidx : HHHHHHHH (32-bits)\n"
		"//       Field 1 : Cmdtype : H (2-bits)\n"
		"\n"
		"6 00000001 6 0 @00000001 \n"
		"9 00000002 9 @00000002 \n");
}

int positionOf(const QString &text, const QString &needle, int offsetInNeedle = 0) {
	const int index = text.indexOf(needle);
	return index < 0 ? -1 : index + offsetInNeedle;
}

} // namespace

class TestDumpStructure : public QObject {
	Q_OBJECT

private slots:
	void detectsMagicLineRegardlessOfSuffix() {
		QVERIFY(looksLikeDump(flatSample()));
		QVERIFY(looksLikeDump(QStringLiteral("  // Struct : X\n")));
		QVERIFY(!looksLikeDump(QStringLiteral("// Something : X\n")));
		QVERIFY(looksLikeDump(QChar(0xFEFF) + QStringLiteral("// Struct : X\n")));
	}

	void parsesFlatStructureWithNestedArray() {
		const Structure structure = parseStructure(flatSample());
		QVERIFY(structure.valid());
		QCOMPARE(structure.name, QStringLiteral("Dump_Demo_Tag"));
		QCOMPARE(structure.headerEndLine, 5);
		QVERIFY(!structure.hasUnion);
		QCOMPARE(structure.layouts.size(), 1);
		const Layout &layout = structure.layouts.first();
		QCOMPARE(layout.leaves.size(), 4);
		QCOMPARE(layout.leaves.at(0).name, QStringLiteral("Frameidx"));
		QCOMPARE(layout.leaves.at(3).name, QStringLiteral("Wxdata[1]"));
		QCOMPARE(layout.leaves.at(3).path,
			QStringLiteral("Wxdata › Wxdata[1]"));
		QCOMPARE(layout.leaves.at(0).bits, 32);
		QCOMPARE(layout.leaves.at(1).bits, 1);
		QCOMPARE(layout.leaves.at(2).bitStart, 33);
		QCOMPARE(layout.leaves.at(3).bitStart, 49);
		QCOMPARE(layout.cmdLeaf, 1);
	}

	void learnsUnionBranchesFromUnambiguousRows() {
		const Structure structure = parseStructure(unionSample());
		QVERIFY(structure.valid());
		QVERIFY(structure.hasUnion);
		QCOMPARE(structure.layouts.size(), 3);
		QCOMPARE(structure.layouts.at(0).branch, QStringLiteral("Mbsync"));
		QCOMPARE(structure.layouts.at(0).leaves.size(), 4);
		QCOMPARE(structure.layouts.at(0).leaves.at(0).name, QStringLiteral("Cmdtype"));
		QCOMPARE(structure.layouts.at(1).branch, QStringLiteral("Mbstripe"));
		QCOMPARE(structure.layouts.at(1).leaves.size(), 4);
		QCOMPARE(structure.layouts.at(2).leaves.size(), 3);
		const QMap<QString, QString> learned = learnCmdBranches(structure, unionSample());
		QCOMPARE(learned.value(QStringLiteral("9")), QStringLiteral("Mbinfo"));

		const Row ambiguousRow = parseRow(QStringLiteral("6 00000001 6 0 @00000001"));
		Resolution resolution = resolveLayout(structure, ambiguousRow, learned);
		QVERIFY(!resolution.matched);
		QVERIFY(resolution.ambiguous);
		QCOMPARE(resolution.cmdName, QStringLiteral("Cmdtype"));
		QCOMPARE(resolution.cmdValue, QStringLiteral("6"));
		QCOMPARE(resolution.candidates.size(), 2);

		QMap<QString, QString> mapping = learned;
		mapping.insert(QStringLiteral("6"), QStringLiteral("Mbstripe"));
		resolution = resolveLayout(structure, ambiguousRow, mapping);
		QVERIFY(resolution.matched);
		QCOMPARE(structure.layouts.at(resolution.layoutIndex).branch,
			QStringLiteral("Mbstripe"));

		const Row uniqueRow = parseRow(QStringLiteral("9 00000002 9 @00000002"));
		resolution = resolveLayout(structure, uniqueRow, {});
		QVERIFY(resolution.matched);
		QCOMPARE(structure.layouts.at(resolution.layoutIndex).branch,
			QStringLiteral("Mbinfo"));
	}

	void parsesRowsAddrAndAnnotation() {
		const Row row = parseRow(
			QStringLiteral("00000001 0 01f2 01f3 @00000016 Codec: AV1Dec, FrameIdx: 0;"));
		QVERIFY(row.valid);
		QVERIFY(row.hasAddr);
		QCOMPARE(row.addr.text, QStringLiteral("@00000016"));
		QCOMPARE(row.values.size(), 4);
		QCOMPARE(row.values.at(2).text, QStringLiteral("01f2"));
		QCOMPARE(row.annotation, QStringLiteral("Codec: AV1Dec, FrameIdx: 0;"));
		QVERIFY(row.annotationStart > row.addr.start);
	}

	void describesDataTokensWithBitRange() {
		const QString text = flatSample();
		const Structure structure = parseStructure(text);
		const int token = positionOf(text, QStringLiteral("01f3"));
		QVERIFY(token >= 0);
		const Description description = describe(text, structure, token, {});
		QVERIFY(description.valid);
		QCOMPARE(description.kind, Description::DataValue);
		QCOMPARE(description.column, 4);
		QCOMPARE(description.path, QStringLiteral("Wxdata › Wxdata[1]"));
		QCOMPARE(description.bits, 16);
		QCOMPARE(description.bitStart, 49);
		QCOMPARE(description.bitEnd, 64);
		QCOMPARE(description.rawValue, QStringLiteral("01f3"));
		QCOMPARE(description.addr, QStringLiteral("@00000016"));
	}

	void describesHeaderDeclarations() {
		const QString text = flatSample();
		const Structure structure = parseStructure(text);
		const int containerLine = positionOf(text, QStringLiteral("Wxdata (unsigned short int)"), 3);
		QVERIFY(containerLine >= 0);
		const Description container = describe(text, structure, containerLine, {});
		QVERIFY(container.valid);
		QCOMPARE(container.kind, Description::HeaderField);
		QVERIFY(container.container);
		QCOMPARE(container.path, QStringLiteral("Wxdata"));

		const int leafLine = positionOf(text, QStringLiteral("Wxdata[1]"), 2);
		const Description leaf = describe(text, structure, leafLine, {});
		QVERIFY(leaf.valid);
		QCOMPARE(leaf.kind, Description::HeaderField);
		QCOMPARE(leaf.bits, 16);
		QCOMPARE(leaf.path, QStringLiteral("Wxdata › Wxdata[1]"));
	}

	void describesAnnotationKeyAndValue() {
		const QString text = flatSample();
		const Structure structure = parseStructure(text);
		const int value = positionOf(text, QStringLiteral("AV1Dec"), 2);
		QVERIFY(value >= 0);
		Description description = describe(text, structure, value, {});
		QVERIFY(description.valid);
		QCOMPARE(description.kind, Description::DataAnnotation);
		QCOMPARE(description.path, QStringLiteral("Codec"));
		QCOMPARE(description.rawValue, QStringLiteral("AV1Dec"));

		const int key = positionOf(text, QStringLiteral("FrameIdx: 0"), 1);
		description = describe(text, structure, key, {});
		QVERIFY(description.valid);
		QCOMPARE(description.path, QStringLiteral("FrameIdx"));
		QCOMPARE(description.rawValue, QStringLiteral("0"));
	}

	void describesAmbiguousUnionColumn() {
		const QString text = unionSample();
		const Structure structure = parseStructure(text);
		const int token = positionOf(text, QStringLiteral("6 00000001 6 0 @"), 0);
		QVERIFY(token >= 0);
		const Description description = describe(text, structure, token, {});
		QVERIFY(description.valid);
		QVERIFY(description.ambiguous);
		QCOMPARE(description.cmdValue, QStringLiteral("6"));
		QCOMPARE(description.candidateBranches.size(), 2);
	}

	void highlightsHeaderColumnsAddrAndAnnotation() {
		const QString text = flatSample();
		const Structure structure = parseStructure(text);
		const QVector<Span> spans = highlight(text, structure);
		QVERIFY(!spans.isEmpty());
		auto styleAt = [&](int position) {
			for (const Span &span : spans) {
				if (position >= span.start && position < span.start + span.length)
					return span.style;
			}
			return -1;
		};
		// 奇偶列不同样式、X 占位单独一档。
		QCOMPARE(styleAt(positionOf(text, QStringLiteral("XXXXXXXX"))), int(StyleUnknownEven));
		QCOMPARE(styleAt(positionOf(text, QStringLiteral("01f2"))), int(StyleTokenEven));
		QCOMPARE(styleAt(positionOf(text, QStringLiteral("01f3"))), int(StyleTokenOdd));
		QCOMPARE(styleAt(positionOf(text, QStringLiteral("@00000016"))), int(StyleAddr));
		QCOMPARE(styleAt(positionOf(text, QStringLiteral("Codec"))), int(StyleAnnoKey));
		QCOMPARE(styleAt(positionOf(text, QStringLiteral("AV1Dec"))), int(StyleAnnoValue));
		// 头部：结构体名、位宽串各有着色，且 (32-bits) 完整覆盖。
		QCOMPARE(styleAt(positionOf(text, QStringLiteral("Dump_Demo_Tag"), 2)),
			int(StyleStructName));
		const int bits = positionOf(text, QStringLiteral("(32-bits)"));
		QVERIFY(bits >= 0);
		for (int i = 0; i < 9; ++i)
			QCOMPARE(styleAt(bits + i), int(StyleBitWidth));
	}
};

QTEST_MAIN(TestDumpStructure)
#include "tst_dump_structure.moc"
