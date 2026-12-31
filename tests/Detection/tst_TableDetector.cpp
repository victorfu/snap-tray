#include <QtTest>

#include "detection/TableDetector.h"

namespace {

OCRTextBlock makeBlock(const QString &text, qreal x, qreal y, qreal width = 0.08, qreal height = 0.03)
{
    OCRTextBlock block;
    block.text = text;
    block.boundingRect = QRectF(x, y, width, height);
    block.confidence = 0.9f;
    return block;
}

} // namespace

class tst_TableDetector : public QObject
{
    Q_OBJECT

private slots:
    void testDetect_EmptyInput();
    void structuredExports();
    void alignedCode();
    void testDetect_SingleRow_NotTable();
    void testDetect_RegularGrid_TableDetected();
    void testDetect_MultiWordCells_KeepColumns();
    void testDetect_ChineseCells();
    void testDetect_SeparateCellsInSameColumn();
    void testDetect_RaggedRows_TableDetectedWithEmptyCell();
    void testDetect_SparseColumnsKeepTheirText();
    void singleLineCaptionsDoNotCreateColumns_data();
    void singleLineCaptionsDoNotCreateColumns();
    void testDetect_Paragraph_NotTable();
    void testDetect_TerminalAlignedOutput_TableDetected();
};

void tst_TableDetector::structuredExports()
{
    const auto table = TableDetector::detect({
        makeBlock("名稱", 0.10, 0.10), makeBlock("Q1", 0.31, 0.10), makeBlock("Q2", 0.52, 0.10),
        makeBlock("A|B", 0.10, 0.145), makeBlock("-12.5", 0.52, 0.145),
        makeBlock("<x>&\"", 0.10, 0.19), makeBlock("0", 0.31, 0.19), makeBlock("4", 0.52, 0.19)
    });
    QVERIFY(table.isTable);
    QCOMPARE(table.cells.size(), 3);
    QCOMPARE(table.cells.at(1), QStringList({"A|B", "", "-12.5"}));
    QCOMPARE(table.tsv, QStringLiteral("名稱\tQ1\tQ2\nA|B\t\t-12.5\n<x>&\"\t0\t4"));
    QCOMPARE(table.markdown().section('\n', 1, 2), QStringLiteral("| --- | --- | --- |\n| A\\|B |  | -12.5 |"));
    QVERIFY(table.html().contains("<td>A|B</td><td></td><td>-12.5</td>"));
    QVERIFY(table.html().contains("&lt;x&gt;&amp;&quot;"));
    QVERIFY(!table.html().contains("<x>"));
}

void tst_TableDetector::alignedCode()
{
    auto blocks = QVector<OCRTextBlock>{
        makeBlock("if x:", 0.10, 0.10, 0.10),
        makeBlock("run()", 0.18, 0.15, 0.10),
        makeBlock("end", 0.10, 0.20, 0.06)
    };
    auto result = TableDetector::detect(blocks);
    QCOMPARE(result.code, QStringLiteral("if x:\n    run()\nend"));
    QVERIFY(result.layout.contains("    run()"));
    QVERIFY(!result.isTable);
    blocks.last().boundingRect = {};
    QVERIFY(TableDetector::detect(blocks).code.isEmpty());
}

void tst_TableDetector::testDetect_EmptyInput()
{
    const TableDetectionResult result = TableDetector::detect({});
    QVERIFY(!result.isTable);
    QVERIFY(result.tsv.isEmpty());
    QCOMPARE(result.rowCount, 0);
    QCOMPARE(result.columnCount, 0);
}

void tst_TableDetector::testDetect_SingleRow_NotTable()
{
    QVector<OCRTextBlock> blocks{
        makeBlock("A", 0.10, 0.10),
        makeBlock("B", 0.30, 0.10),
        makeBlock("C", 0.55, 0.10),
    };

    const TableDetectionResult result = TableDetector::detect(blocks);
    QVERIFY(!result.isTable);
    QVERIFY(result.tsv.isEmpty());
}

void tst_TableDetector::testDetect_RegularGrid_TableDetected()
{
    QVector<OCRTextBlock> blocks{
        makeBlock("Name", 0.10, 0.10),
        makeBlock("Score", 0.315, 0.102),
        makeBlock("Rank", 0.57, 0.099),

        makeBlock("Alice", 0.102, 0.145),
        makeBlock("95", 0.318, 0.147),
        makeBlock("1", 0.572, 0.143),

        makeBlock("Bob", 0.098, 0.19),
        makeBlock("88", 0.314, 0.191),
        makeBlock("2", 0.568, 0.189),
    };

    const TableDetectionResult result = TableDetector::detect(blocks);
    QVERIFY(result.isTable);
    QCOMPARE(result.rowCount, 3);
    QCOMPARE(result.columnCount, 3);
    QCOMPARE(result.tsv, QStringLiteral("Name\tScore\tRank\nAlice\t95\t1\nBob\t88\t2"));
}

void tst_TableDetector::testDetect_MultiWordCells_KeepColumns()
{
    QVector<OCRTextBlock> blocks{
        makeBlock("Full", 0.10, 0.10),
        makeBlock("Name", 0.17, 0.10),
        makeBlock("Age", 0.52, 0.10),

        makeBlock("Alice", 0.10, 0.145),
        makeBlock("Smith", 0.185, 0.145),
        makeBlock("30", 0.52, 0.145),

        makeBlock("Bob", 0.10, 0.19),
        makeBlock("Jones", 0.17, 0.19),
        makeBlock("28", 0.52, 0.19),
    };

    const TableDetectionResult result = TableDetector::detect(blocks);
    QVERIFY(result.isTable);
    QCOMPARE(result.rowCount, 3);
    QCOMPARE(result.columnCount, 2);
    QCOMPARE(result.tsv, QStringLiteral("Full Name\tAge\nAlice Smith\t30\nBob Jones\t28"));
}

void tst_TableDetector::testDetect_SeparateCellsInSameColumn()
{
    // Wider cells on other rows establish a shared column; the first row's
    // two short blocks are farther apart than the word-joining threshold.
    QVector<OCRTextBlock> blocks{
        makeBlock(QStringLiteral("甲"), 0.1, 0.1, 0.002),
        makeBlock(QStringLiteral("乙"), 0.18, 0.1, 0.002),
        makeBlock(QStringLiteral("42"), 0.5, 0.1, 0.2),
        makeBlock(QStringLiteral("丙"), 0.1, 0.2, 0.2),
        makeBlock(QStringLiteral("42"), 0.5, 0.2, 0.2),
        makeBlock(QStringLiteral("丁"), 0.1, 0.3, 0.2),
        makeBlock(QStringLiteral("42"), 0.5, 0.3, 0.2),
    };
    const auto result = TableDetector::detect(blocks);
    QVERIFY(result.isTable);
    QCOMPARE(result.tsv, QStringLiteral("甲 乙\t42\n丙\t42\n丁\t42"));
}

void tst_TableDetector::testDetect_ChineseCells()
{
    const auto result = TableDetector::detect({
        makeBlock(QStringLiteral("姓"), 0.10, 0.10),
        makeBlock(QStringLiteral("名"), 0.17, 0.10),
        makeBlock("Age", 0.52, 0.10),
        makeBlock(QStringLiteral("庭"), 0.10, 0.145),
        makeBlock(QStringLiteral("宇"), 0.17, 0.145),
        makeBlock("30", 0.52, 0.145),
        // A native line (as returned by macOS) retains intentional spaces.
        makeBlock(QStringLiteral("庭 宇"), 0.10, 0.19),
        makeBlock("28", 0.52, 0.19),
    });
    QVERIFY(result.isTable);
    QCOMPARE(result.tsv, QStringLiteral("姓名\tAge\n庭宇\t30\n庭 宇\t28"));
}

void tst_TableDetector::testDetect_RaggedRows_TableDetectedWithEmptyCell()
{
    QVector<OCRTextBlock> blocks{
        makeBlock("A", 0.10, 0.10),
        makeBlock("B", 0.31, 0.10),
        makeBlock("C", 0.52, 0.10),

        makeBlock("D", 0.101, 0.145),
        makeBlock("F", 0.521, 0.145),

        makeBlock("G", 0.099, 0.19),
        makeBlock("H", 0.309, 0.19),
        makeBlock("I", 0.519, 0.19),
    };

    const TableDetectionResult result = TableDetector::detect(blocks);
    QVERIFY(result.isTable);
    QCOMPARE(result.rowCount, 3);
    QCOMPARE(result.columnCount, 3);

    const QStringList lines = result.tsv.split(QLatin1Char('\n'));
    QCOMPARE(lines.size(), 3);
    QCOMPARE(lines[1], QStringLiteral("D\t\tF"));
}

void tst_TableDetector::testDetect_SparseColumnsKeepTheirText()
{
    const auto result = TableDetector::detect({
        makeBlock("Name", 0.10, 0.10), makeBlock("Notes", 0.32, 0.10),
        makeBlock("Rank", 0.54, 0.10), makeBlock("Extra", 0.76, 0.10),
        makeBlock("Alice", 0.10, 0.15), makeBlock("1", 0.54, 0.15),
        makeBlock("Bob", 0.10, 0.20), makeBlock("New", 0.32, 0.20), makeBlock("2", 0.54, 0.20),
        makeBlock("Carol", 0.10, 0.25), makeBlock("3", 0.54, 0.25),
    });
    QVERIFY(result.isTable);
    QCOMPARE(result.columnCount, 4);
    QCOMPARE(result.cells.at(2), QStringList({"Bob", "New", "2", ""}));
    QCOMPARE(result.tsv, QStringLiteral("Name\tNotes\tRank\tExtra\nAlice\t\t1\t\nBob\tNew\t2\t\nCarol\t\t3\t"));
}

void tst_TableDetector::singleLineCaptionsDoNotCreateColumns_data()
{
    QTest::addColumn<qreal>("titleX");
    QTest::addColumn<qreal>("footerX");
    QTest::newRow("off-grid") << 0.35 << 0.75;
    QTest::newRow("left-aligned") << 0.10 << 0.10;
}

void tst_TableDetector::singleLineCaptionsDoNotCreateColumns()
{
    QFETCH(qreal, titleX);
    QFETCH(qreal, footerX);
    QVector<OCRTextBlock> blocks{
        makeBlock("Title", titleX, 0.05),
        makeBlock("Name", 0.10, 0.10), makeBlock("Rank", 0.54, 0.10),
        makeBlock("Alice", 0.10, 0.15), makeBlock("1", 0.54, 0.15),
    };
    auto withFooter = [footerX](QVector<OCRTextBlock> rows) {
        rows.append(makeBlock("Footer", footerX, 0.25));
        return TableDetector::detect(rows);
    };
    const auto small = withFooter(blocks);
    QVERIFY(small.isTable);
    QCOMPARE(small.columnCount, 2);
    QCOMPARE(small.tsv, QStringLiteral("Title\t\nName\tRank\nAlice\t1\nFooter\t"));

    blocks << makeBlock("Bob", 0.10, 0.20) << makeBlock("2", 0.54, 0.20);
    const auto result = withFooter(blocks);
    QVERIFY(result.isTable);
    QCOMPARE(result.columnCount, 2);
    QCOMPARE(result.tsv, QStringLiteral("Title\t\nName\tRank\nAlice\t1\nBob\t2\nFooter\t"));
}

void tst_TableDetector::testDetect_Paragraph_NotTable()
{
    QVector<OCRTextBlock> blocks{
        makeBlock("This", 0.05, 0.10),
        makeBlock("is", 0.19, 0.10),
        makeBlock("text", 0.34, 0.10),

        makeBlock("with", 0.15, 0.145),
        makeBlock("varying", 0.30, 0.145),
        makeBlock("offsets", 0.46, 0.145),

        makeBlock("across", 0.25, 0.19),
        makeBlock("lines", 0.41, 0.19),
        makeBlock("only", 0.57, 0.19),
    };

    const TableDetectionResult result = TableDetector::detect(blocks);
    QVERIFY(!result.isTable);
    QVERIFY(result.tsv.isEmpty());
}

void tst_TableDetector::testDetect_TerminalAlignedOutput_TableDetected()
{
    QVector<OCRTextBlock> blocks{
        makeBlock("PID", 0.08, 0.10),
        makeBlock("CPU%", 0.30, 0.10),
        makeBlock("MEM", 0.47, 0.10),

        makeBlock("123", 0.081, 0.145),
        makeBlock("5", 0.301, 0.145),
        makeBlock("120M", 0.468, 0.145),

        makeBlock("42", 0.079, 0.19),
        makeBlock("17", 0.302, 0.19),
        makeBlock("980M", 0.471, 0.19),
    };

    const TableDetectionResult result = TableDetector::detect(blocks);
    QVERIFY(result.isTable);
    QCOMPARE(result.rowCount, 3);
    QCOMPARE(result.columnCount, 3);
    QCOMPARE(result.tsv, QStringLiteral("PID\tCPU%\tMEM\n123\t5\t120M\n42\t17\t980M"));
}

QTEST_MAIN(tst_TableDetector)
#include "tst_TableDetector.moc"
