#include "resources/FontPolicy.h"
#include "Diagram.h"
#include "app/MarkdownEditor.h"
#include "app/Theme.h"
#include "app/MathRenderer.h"
#include <QElapsedTimer>
#include <QAbstractTextDocumentLayout>
#include "editor/SnippetHighlight.h"

#include "editor/EditorView.h"
#include <QAction>
#include <QComboBox>
#include <QApplication>
#include <QTabWidget>
#include <QTreeWidget>
#include <QToolBar>
#include <QSplitter>
#include <QDesktopServices>
#include <QMouseEvent>
#include <QInputDialog>
#include <QFileDialog>
#include <QTextDocumentFragment>
#include <QEvent>
#include <QLabel>
#include <QKeyEvent>
#include <QTextList>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QToolButton>
#include <QTimer>
#include <Scintilla.h>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextEdit>
#include <QTextTable>
#include <QUuid>
#include <QVBoxLayout>

namespace svedit {
namespace {
class Reader final : public QTextEdit {
public:
	using QTextEdit::QTextEdit;
	QString root;

	void keyPressEvent(QKeyEvent *event) override {
		QTextEdit::keyPressEvent(event);
		// Ignored keys would otherwise reach the underlying Scintilla editor.
		if (isReadOnly())
			event->accept();
	}

	QVariant loadResource(int type, const QUrl &url) override {
		// Resolve symlinks before checking containment. Never delegate URLs to the browser.
		if (type != QTextDocument::ImageResource || root.isEmpty() || !url.isRelative()
			|| !url.authority().isEmpty() || QDir::isAbsolutePath(url.path()))
			return blockedImage();
		const QFileInfo file(QDir(root), url.path());
		const QString path = file.canonicalFilePath();
		if (!file.isFile() || !path.startsWith(root + QLatin1Char('/')))
			return blockedImage();
		QImageReader reader(path);
		const QSize size = reader.size();
		if (!size.isValid() || qint64(size.width()) * size.height() > 32000000)
			return blockedImage();
		if (size.width() > 1000)
			reader.setScaledSize(size.scaled(1000, size.height(), Qt::KeepAspectRatio));
		const QImage image = reader.read();
		return image.isNull() ? blockedImage() : image;
	}

private:
	// An invalid QVariant permits QTextDocument to fall back to loading file: URLs.
	static QImage blockedImage() {
		QImage placeholder(1, 1, QImage::Format_ARGB32);
		placeholder.fill(Qt::transparent);
		return placeholder;
	}
};
}

MarkdownEditor::MarkdownEditor(EditorView *editor, QAction *mode) : QWidget(editor),
	m_editor(editor), m_outline(new QTreeWidget(this)), m_reader(new Reader(this)),
	m_notice(new QLabel(this)), m_refresh(new QTimer(this)) {
	setObjectName(QStringLiteral("markdownEditor"));
	setAutoFillBackground(true);
	setGeometry(editor->rect());
	editor->installEventFilter(this);
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	auto *bar = new QToolBar(this);
	bar->setObjectName(QStringLiteral("markdownTools"));
	bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
	layout->addWidget(bar);
	m_navigation = new QTabWidget(this);
	m_files = new QTreeWidget(m_navigation);
	m_files->setObjectName("markdownOpenFiles");
	m_files->setHeaderHidden(true);
	m_files->setIndentation(14);
	m_navigation->addTab(m_outline, "大纲");
	m_navigation->addTab(m_files, "已打开");
	auto *host = editor->window();
	m_navigation->setCurrentIndex(host->property("mdNavigationTab").toInt());
	connect(m_navigation, &QTabWidget::currentChanged, host, [host](int index) {
		if (index >= 0)
			host->setProperty("mdNavigationTab", index);
	});
	connect(m_files, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
		const auto path = item->data(0, Qt::UserRole).toString();
		if (!path.isEmpty())
			emit openDocument(path, {});
		else
			item->setExpanded(!item->isExpanded());
	});
	auto *outline = bar->addAction(QStringLiteral("导航"));
	outline->setCheckable(true);
	outline->setChecked(true);
	connect(outline, &QAction::toggled, m_navigation, &QWidget::setVisible);
	bar->addAction(QStringLiteral("源码"), mode, &QAction::trigger)->setToolTip(mode->shortcut().toString(QKeySequence::NativeText));
	auto *edit = bar->addAction(QStringLiteral("编辑"));
	edit->setObjectName("markdownEdit");
	edit->setCheckable(true);
	auto *themes = new QComboBox;
	themes->setObjectName("markdownTheme");
	themes->setToolTip("当前 Markdown 标签的排版主题");
	themes->addItem("跟随编辑器", QString());
	for (const QString &id : QStringList{"light", "sepia", "green", "solarized-light", "one-dark", "monokai", "dracula", "navy"})
		themes->addItem(themeById(id).title, id);
	themes->setCurrentIndex(qMax(0, themes->findData(editor->property("markdownTheme").toString())));
	bar->addWidget(themes);
	connect(themes, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, themes] {
		m_editor->setProperty("markdownTheme", themes->currentData());
		refresh(m_theme);
	});
	const int firstEditAction = bar->actions().size();
	bar->addSeparator();
	auto button = [this, bar](const QString &title, const QString &marker) {
		auto *action = bar->addAction(title);
		connect(action, &QAction::triggered, this, [this, marker] { format(marker); });
	};
	button(QStringLiteral("正文"), QString());
	for (int i = 1; i <= 3; ++i)
		button(QStringLiteral("H%1").arg(i), QString(i, '#') + ' ');
	bar->addSeparator();
	button("粗体", "**");
	button("斜体", "*");
	button("删除线", "~~");
	button("代码", "`");
	bar->addSeparator();
	button("列表", "- ");
	button("编号", "1. ");
	button("待办", "- [ ] ");
	button("引用", "> ");
	bar->addSeparator();
	for (const QString &kind : QStringList{"链接", "图片", "表格", "行内公式", "独立公式", "时序图", "代码块", "分隔线"}) {
		auto *action = bar->addAction(kind);
		connect(action, &QAction::triggered, this, [this, kind] { insertMarkup(kind); });
	}
	for (int i = 4; i <= 6; ++i)
		button(QStringLiteral("H%1").arg(i), QString(i, '#') + ' ');
	const auto editingActions = bar->actions().mid(firstEditAction);
	auto setEditing = [this, edit, editingActions](bool editing) {
		m_editor->setProperty("markdownEditing", editing);
		m_reader->setReadOnly(!editing);
		edit->setText(editing ? QStringLiteral("阅读") : QStringLiteral("编辑"));
		for (auto *action : editingActions)
			action->setVisible(editing);
	};
	edit->setChecked(editor->property("markdownEditing").toBool());
	setEditing(edit->isChecked());
	connect(edit, &QAction::toggled, this, [this, setEditing](bool editing) {
		setEditing(editing);
		focusText();
	});
	layout->addWidget(m_notice);
	m_notice->setTextFormat(Qt::PlainText);
	m_notice->hide();
	m_reader->installEventFilter(this);
	m_reader->setAcceptRichText(false);
	m_reader->setUndoRedoEnabled(false);
	m_reader->setObjectName(QStringLiteral("markdownText"));
	m_refresh->setSingleShot(true);
	connect(m_refresh, &QTimer::timeout, this, [this] { refresh(m_theme); });
	connect(editor, &EditorView::textModified, this, [this] {
		if (!m_busy && !isHidden())
			m_refresh->start(0);
	});
	connect(m_reader->document(), &QTextDocument::contentsChange, this, &MarkdownEditor::changed);
	auto *split = new QSplitter(Qt::Horizontal, this);
	layout->addWidget(split, 1);
	split->addWidget(m_navigation);
	split->addWidget(m_reader);
	split->setStretchFactor(1, 1);
	split->setSizes({210, 680});
	split->setChildrenCollapsible(false);
	m_outline->setObjectName("markdownOutline");
	m_outline->setHeaderHidden(true);
	m_outline->setIndentation(14);
	m_outline->setMinimumWidth(88);
	m_outline->setExpandsOnDoubleClick(true);
	m_reader->setAcceptDrops(false);
	m_reader->document()->setDocumentMargin(20);
	m_reader->viewport()->installEventFilter(this);
	m_reader->viewport()->setMouseTracking(true);
	auto navigate = [this](QTreeWidgetItem *item) {
		QTextCursor cursor(m_reader->document());
		cursor.setPosition(item->data(0, Qt::UserRole).toInt());
		m_reader->setTextCursor(cursor);
		m_reader->ensureCursorVisible();
	};
	connect(m_outline, &QTreeWidget::itemClicked, this, navigate);
	connect(m_outline, &QTreeWidget::itemActivated, this, navigate);
	connect(m_reader, &QTextEdit::cursorPositionChanged, this, [this] {
		if (m_busy)
			return;
		for (int i = m_items.size() - 1; i >= 0; --i) {
			if (m_items[i]->data(0, Qt::UserRole).toInt() <= m_reader->textCursor().position()) {
				m_outline->setCurrentItem(m_items[i]);
				break;
			}
		}
	});
}

void MarkdownEditor::focusText() {
	m_reader->setFocus();
}

bool MarkdownEditor::eventFilter(QObject *watched, QEvent *event) {
	if (watched == m_reader->viewport() && (event->type() == QEvent::MouseMove
		|| event->type() == QEvent::MouseButtonDblClick || event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease)) {
		auto *mouse = static_cast<QMouseEvent *>(event);
		const QString href = m_reader->anchorAt(mouse->pos());
		const int at = m_reader->document()->documentLayout()->hitTest(mouse->pos() +
			QPoint(m_reader->horizontalScrollBar()->value(), m_reader->verticalScrollBar()->value()), Qt::ExactHit);
		auto hit = m_reader->textCursor();
		if (at >= 0 && at < m_reader->document()->characterCount() - 1) {
			hit.setPosition(at);
			hit.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
			const int timing = hit.charFormat().intProperty(QTextFormat::UserProperty + 10);
			if (!m_reader->isReadOnly() && timing > 0 && timing <= m_timings.size() && mouse->button() == Qt::LeftButton
				&& event->type() == QEvent::MouseButtonDblClick) {
				const auto item = m_timings[timing - 1];
				auto json = item.raw.mid(item.begin, item.length).toUtf8();
				const auto before = json;
				if (svdiag::editWave(this, json) && before != json) {
					const int start = item.start + item.begin;
					if (m_source.mid(item.start, item.raw.size()) != item.raw ||
						!replace(start, start + item.length, QString::fromUtf8(json).trimmed() + "\n"))
						rejectEdit();
					else
						refresh(m_theme);
				}
				return true;
			}
			int id = hit.charFormat().intProperty(QTextFormat::UserProperty + 9);
			if (!m_reader->isReadOnly() && id > 0 && mouse->button() == Qt::LeftButton && event->type() == QEvent::MouseButtonRelease
				&& !m_reader->textCursor().hasSelection()) {
				editFormula(id - 1);
				return true;
			}
		}
		if (event->type() == QEvent::MouseMove)
			m_reader->viewport()->setCursor(href.isEmpty() ? Qt::IBeamCursor : Qt::PointingHandCursor);
		else if (mouse->button() == Qt::LeftButton) {
			if (event->type() == QEvent::MouseButtonPress) {
				m_pressed = href;
				m_pressPos = mouse->pos();
			} else if (!m_pressed.isEmpty() && (mouse->pos() - m_pressPos).manhattanLength() < QApplication::startDragDistance()
				&& !m_reader->textCursor().hasSelection()) {
				const auto target = m_pressed;
				m_pressed.clear();
				QTimer::singleShot(0, this, [this, target] { follow(target); });
			}
		}
	}
	if (watched == m_reader && !m_reader->isReadOnly() && event->type() == QEvent::KeyPress) {
		auto *key = static_cast<QKeyEvent *>(event);
		if (key->matches(QKeySequence::Bold) || key->matches(QKeySequence::Italic)) {
			format(key->matches(QKeySequence::Bold) ? QStringLiteral("**") : QStringLiteral("*"));
			return true;
		}
	}
	if (watched == m_editor && !isHidden()) {
		if (event->type() == QEvent::Resize)
			setGeometry(m_editor->rect());
		if (event->type() == QEvent::FocusIn)
			focusText();
	}
	return QWidget::eventFilter(watched, event);
}

void MarkdownEditor::editFormula(int index) {
	if (index < 0 || index >= m_formulas.size())
		return;
	const auto f = m_formulas[index];
	const int n = f.display ? 2 : 1;
	bool ok = false;
	auto text = QInputDialog::getMultiLineText(this, "编辑公式", "LaTeX（不含外层美元符号）",
		f.raw.mid(n, f.raw.size() - 2*n), &ok);
	if (!ok || text.trimmed().isEmpty())
		return;
	if (!f.display)
		text.replace('\n', ' ');
	if (m_source.mid(f.start, f.raw.size()) != f.raw ||
		!replace(f.start, f.start + f.raw.size(), f.raw.left(n) + text + f.raw.right(n))) {
		rejectEdit();
		return;
	}
	refresh(m_theme);
}

void MarkdownEditor::setFonts(const AppSettings &settings) {
	const auto body = settings.fonts.value("markdown");
	const auto heading = settings.fonts.value("heading");
	const auto code = settings.fonts.value("mdCode");
	m_overrideBody = !body.empty();
	m_overrideHeading = !heading.empty();
	m_explicitHeadingSize = heading.size > 0;
	m_overrideCode = !code.empty();
	m_bodyFont = areaFont(QApplication::font(), body);
	m_headingFont = areaFont(m_bodyFont, heading);
	m_codeFont = areaFont(codeFont(settings), code);
	m_reader->setFont(m_bodyFont);
}

void MarkdownEditor::applyDocumentFonts() {
	if (!m_overrideBody && !m_overrideCode && !m_overrideHeading)
		return;
	// 只改字符格式，不替换文本或图片。先收集范围，避免格式合并使迭代器失效。
	auto *doc = m_reader->document();
	struct Span { int start, end; QTextCharFormat style; };
	QVector<Span> spans;
	for (auto block = doc->begin(); block.isValid(); block = block.next()) {
		const auto format = block.blockFormat();
		const bool heading = format.headingLevel() > 0;
		const bool fenced = format.hasProperty(QTextFormat::BlockCodeLanguage)
			|| format.hasProperty(QTextFormat::BlockCodeFence);
		for (auto it = block.begin(); !it.atEnd(); ++it) {
			const auto fragment = it.fragment();
			auto style = fragment.charFormat();
			if (style.isImageFormat())
				continue;
			// Qt5 的 Markdown 导入器给行内代码写完整字体属性，系统等宽字体
			// 有时不设置 FixedPitch。普通文本及强调只写各自的局部属性。
			const bool code = fenced || style.fontFixedPitch()
				|| (style.hasProperty(QTextFormat::FontFamilies)
					&& style.hasProperty(QTextFormat::FontStyleHint));
			if (code ? !m_overrideCode : !(m_overrideBody || (heading && m_overrideHeading)))
				continue;
			const auto font = code ? m_codeFont : heading ? m_headingFont : m_bodyFont;
			style.setFontFamilies(font.families());
			if (heading && !code && m_explicitHeadingSize)
				style.clearProperty(QTextFormat::FontSizeAdjustment);
			if (font.pointSizeF() > 0)
				style.setFontPointSize(font.pointSizeF());
			spans.append(Span{fragment.position(), fragment.position() + fragment.length(), style});
		}
	}
	QTextCursor cursor(doc);
	cursor.beginEditBlock();
	for (const auto &span : spans) {
		cursor.setPosition(span.start);
		cursor.setPosition(span.end, QTextCursor::KeepAnchor);
		cursor.setCharFormat(span.style);
	}
	cursor.endEditBlock();
}

void MarkdownEditor::refresh(const QString &theme) {
	QScopedValueRollback<bool> guard(m_busy, true);
	m_refresh->stop();
	m_theme = theme;
	const QString path = m_editor->filePath();
	const QString latest = m_editor->documentText();
	const bool reset = isHidden();
	const auto oldCursor = m_reader->textCursor();
	const int anchor = oldCursor.anchor();
	const bool keepSelection = !reset && oldCursor.hasSelection() && latest == m_source;
	const QString previous = keepSelection ? m_rendered : QString();
	int caret = reset ? 0 : oldCursor.position();
	const int sourceCaret = m_source == latest ? m_offsets.value(caret - 1, -1) : -1;
	m_source = latest;
	auto *scroll = m_reader->verticalScrollBar();
	const int position = reset ? 0 : scroll->value();
	QSet<int> collapsed;
	for (int i = 0; i < m_items.size(); ++i)
		if (m_items[i]->childCount() && !m_items[i]->isExpanded())
			collapsed.insert(i);
	m_items.clear();
	m_outline->clear();
	QTreeWidgetItem *parents[7] = {m_outline->invisibleRootItem()};
	static_cast<Reader *>(m_reader)->root = path.isEmpty() ? QString() : QFileInfo(path).canonicalPath();
	auto *doc = m_reader->document();
	QList<QPair<QString, QString>> tables;
	doc->setMarkdown(displaySource(tables), QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
	for (const auto &entry : tables) {
		auto marker = doc->find(entry.first);
		if (!marker.isNull())
			marker.insertHtml(entry.second);
	}
	for (int i = 0; i < m_timings.size(); ++i) {
		const auto &item = m_timings[i];
		auto cursor = doc->find(item.marker);
		if (cursor.isNull()) continue;
		QTextImageFormat fmt;
		fmt.setName("svtiming:" + item.marker);
		fmt.setToolTip("双击编辑时序图");
		fmt.setProperty(QTextFormat::UserProperty + 10, i + 1);
		const auto size = item.image.size().scaled(qBound(260, m_reader->viewport()->width() - 32, 1100), 640, Qt::KeepAspectRatio);
		fmt.setWidth(size.width());
		fmt.setHeight(size.height());
		doc->addResource(QTextDocument::ImageResource, QUrl(fmt.name()), item.image);
		cursor.insertImage(fmt);
	}
	const auto preset = m_editor->property("markdownTheme").toString();
	const auto &page = themeById(preset.isEmpty() ? theme : preset);
	const auto &colors = page.editor;
	doc->setDocumentMargin(preset.isEmpty() ? 20 : 28);
	QElapsedTimer budget;
	budget.start();
	QString warning;
	for (int i = 0; i < m_formulas.size(); ++i) {
		const auto &f = m_formulas[i];
		auto cursor = doc->find(f.marker);
		if (cursor.isNull())
			continue;
		const int n = f.display ? 2 : 1;
		const auto tex = f.raw.mid(n, f.raw.size() - 2*n).trimmed();
		QString error;
		auto image = budget.elapsed() < 1500 ? renderFormula(tex, f.display, colors.foreground, error) : QImage();
		QTextImageFormat fmt;
		fmt.setProperty(QTextFormat::UserProperty + 9, i + 1);
		fmt.setToolTip(f.raw);
		if (image.isNull()) {
			warning = error.isEmpty() ? QStringLiteral("超出渲染限制") : error;
			QTextCharFormat fallback;
			fallback.setProperty(QTextFormat::UserProperty + 9, i + 1);
			fallback.setToolTip(warning);
			cursor.insertText(f.raw, fallback);
			continue;
		}
		fmt.setName("svformula:" + f.marker);
		fmt.setWidth(image.width() / 2.0);
		fmt.setHeight(image.height() / 2.0);
		fmt.setVerticalAlignment(QTextCharFormat::AlignMiddle);
		doc->addResource(QTextDocument::ImageResource, QUrl(fmt.name()), image);
		cursor.insertImage(fmt);
		if (f.display) {
			QTextBlockFormat style;
			style.setAlignment(Qt::AlignCenter);
			cursor.mergeBlockFormat(style);
		}
	}
	if (!warning.isEmpty()) {
		m_notice->setText("公式保留源码：" + warning);
		m_notice->show();
	} else if (m_notice->text().startsWith("公式保留源码"))
		m_notice->hide();
	QPalette palette = preset.isEmpty() ? this->palette() : page.palette;
	palette.setColor(QPalette::Base, colors.background);
	palette.setColor(QPalette::Text, colors.foreground);
	m_reader->setPalette(palette);
	m_reader->viewport()->setPalette(palette);
	m_reader->viewport()->setBackgroundRole(QPalette::Base);
	m_reader->viewport()->setAutoFillBackground(true);
	for (auto block = doc->begin(); block.isValid(); block = block.next()) {
		auto format = block.blockFormat();
		const int level = format.headingLevel();
		QTextCursor cursor(block);
		if (auto *table = cursor.currentTable()) {
			if (table->firstPosition() == block.position()) {
				auto style = table->format();
				style.setCellPadding(6);
				style.setCellSpacing(0);
				table->setFormat(style);
			}
		}
		if (!preset.isEmpty()) {
			const bool code = format.hasProperty(QTextFormat::BlockCodeLanguage);
			if (level > 0) {
				QTextCharFormat heading;
				heading.setForeground(level == 1 ? colors.keyword : colors.keyword2);
				cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
				cursor.mergeCharFormat(heading);
				cursor.clearSelection();
			} else if (code) {
				format.setBackground(page.palette.alternateBase());
				cursor.setBlockFormat(format);
			} else if (!cursor.currentTable()) {
				format.setLineHeight(135, QTextBlockFormat::ProportionalHeight);
				format.setBottomMargin(cursor.currentList() ? 3 : 10);
				cursor.setBlockFormat(format);
			}
		}
		if (level > 0) {
			format.setTopMargin(block == doc->begin() ? 0 : 18);
			format.setBottomMargin(9);
			cursor.setBlockFormat(format);
			int parent = level - 1;
			while (parent > 0 && !parents[parent])
				--parent;
			auto *item = new QTreeWidgetItem(parents[parent], QStringList{block.text()});
			item->setData(0, Qt::UserRole, block.position());
			item->setToolTip(0, block.text());
			parents[level] = item;
			for (int i = level + 1; i <= 6; ++i)
				parents[i] = nullptr;
			m_items.append(item);
		}
		const QString language = format.stringProperty(QTextFormat::BlockCodeLanguage).toLower();
		if (language != QStringLiteral("sv") && language != QStringLiteral("systemverilog")
			&& language != QStringLiteral("verilog"))
			continue;
		// Copy only token formats, keeping the Markdown parser's text and block positions.
		QTextDocument tokens;
		tokens.setHtml(highlightCodeFragmentHtml(block.text(), QStringLiteral("systemverilog"), colors));
		for (auto it = tokens.begin().begin(); !it.atEnd(); ++it) {
			const auto fragment = it.fragment();
			if (fragment.position() + fragment.length() > block.text().size())
				break;
			cursor.setPosition(block.position() + fragment.position());
			cursor.setPosition(cursor.position() + fragment.length(), QTextCursor::KeepAnchor);
			cursor.mergeCharFormat(fragment.charFormat());
		}
	}
	applyDocumentFonts();
	m_outline->expandAll();
	for (int i : collapsed)
		if (i < m_items.size())
			m_items[i]->setExpanded(false);
	mapSource();
	if (sourceCaret >= 0 && !reset) {
		const int mapped = m_offsets.indexOf(sourceCaret);
		if (mapped >= 0)
			caret = mapped + 1;
	}
	QTextCursor restored(doc);
	if (keepSelection && previous == m_rendered) {
		restored.setPosition(anchor);
		restored.setPosition(caret, QTextCursor::KeepAnchor);
	} else {
		restored.setPosition(qMin(caret, doc->characterCount() - 1));
	}
	m_reader->setTextCursor(restored);
	scroll->setValue(position);
}

// Match visible text runs in order. Punctuation, image URLs and table separators
// stay outside the editable ranges. Never serialize the whole QTextDocument.
void MarkdownEditor::mapSource() {
	auto *doc = m_reader->document();
	m_rendered = doc->toPlainText();
	m_offsets.fill(-1, m_rendered.size());
	int pos = 0;
	for (auto block = doc->begin(); block.isValid(); block = block.next()) {
		const bool inTable = QTextCursor(block).currentTable();
		while (pos < m_source.size()) {
			int eol = m_source.indexOf('\n', pos);
			if (eol < 0)
				eol = m_source.size();
			const QString line = m_source.mid(pos, eol - pos).trimmed();
			if (line == QStringLiteral("|") && eol < m_source.size()) {
				pos = eol + 1;
				continue;
			}
			if (!line.isEmpty() && !line.startsWith(QStringLiteral("```"))
				&& !line.startsWith(QStringLiteral("~~~"))
				&& !(inTable && line.contains(QLatin1Char('-'))
					&& line.contains(QLatin1Char('|')) && !line.contains(QRegularExpression("[^ :|\\-]"))))
				break;
			pos = eol + 1;
		}
		for (auto it = block.begin(); !it.atEnd(); ++it) {
			const auto f = it.fragment();
			const int timing = f.charFormat().intProperty(QTextFormat::UserProperty + 10);
			if (timing > 0 && timing <= m_timings.size()) {
				const auto &item = m_timings[timing - 1];
				pos = item.start + item.raw.size();
				continue;
			}
			const int formula = f.charFormat().intProperty(QTextFormat::UserProperty + 9);
			if (formula > 0 && formula <= m_formulas.size()) {
				const auto &eq = m_formulas[formula - 1];
				pos = eq.start + eq.raw.size();
				continue;
			}
			if (f.charFormat().isImageFormat()) {
				const int end = m_source.indexOf(QLatin1Char(')'), pos);
				if (end >= 0)
					pos = end + 1;
				continue;
			}
			const QString text = f.text();
			if (it == block.begin() && !inTable && !block.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage)) {
				static const QRegularExpression prefix(QStringLiteral("^[ ]{0,3}(?:#{1,6}|- \\[[ xX]\\]|[-+*>]|[0-9]+[.]) +"));
				const auto match = prefix.match(m_source.mid(pos, 64));
				if (match.hasMatch())
					pos += match.capturedLength();
			}
			const int start = m_searchable.indexOf(text, pos);
			// Markdown joins soft line breaks and collapses runs of spaces.
			// Preserve original whitespace by mapping each visible word separately.
			if (text.contains(' ') && (start < 0 || start > pos)) {
				static const QRegularExpression words(QStringLiteral("\\S+"));
				auto parts = words.globalMatch(text);
				int scan = pos;
				bool complete = true;
				while (parts.hasNext()) {
					const auto word = parts.next();
					const int at = m_searchable.indexOf(word.captured(), scan);
					if (at < 0 || !m_searchable.mid(scan, at - scan).trimmed().isEmpty()) {
						complete = false;
						break;
					}
					if (word.capturedStart() && at > scan)
						m_offsets[f.position() + word.capturedStart() - 1] = at - 1;
					for (int j = 0; j < word.capturedLength(); ++j)
						m_offsets[f.position() + word.capturedStart() + j] = at + j;
					scan = at + word.capturedLength();
				}
				if (complete && scan > pos) {
					pos = scan;
					continue;
				}
			}
			// Blank lines and table rules are syntax. Never jump past unconsumed prose.
			static const QRegularExpression skippedText(QStringLiteral("[\\p{L}\\p{N}]"));
			if (start < 0 || m_searchable.mid(pos, start - pos).contains(skippedText))
				return; // Do not guess where subsequent runs belong after a decoding mismatch.
			for (int i = 0; i < text.size(); ++i)
				m_offsets[f.position() + i] = start + i;
			pos = start + text.size();
			if (f.charFormat().isAnchor() && m_source.mid(pos, 2) == QStringLiteral("](")) {
				const int end = m_source.indexOf(QLatin1Char(')'), pos);
				if (end >= 0)
					pos = end + 1;
			}
		}
	}
}

bool MarkdownEditor::range(int from, int to, int &start, int &end) const {
	if (from < 0 || to < from || to > m_offsets.size())
		return false;
	start = m_offsets.value(from, -1);
	if (from == to) {
		if (start < 0 && m_offsets.value(from - 1, -1) >= 0) {
			start = m_offsets[from - 1] + 1;
			// Typing after a completed inline span belongs outside its closing marker.
			if (!m_reader->document()->findBlock(from).blockFormat().hasProperty(QTextFormat::BlockCodeLanguage)) {
				while (start < m_source.size() && QStringLiteral("*_`~").contains(m_source.at(start)))
					++start;
			}
		}
		if (m_rendered.isEmpty() && m_source.trimmed().isEmpty())
			start = 0;
		end = start;
		return start >= 0;
	}
	end = m_offsets[to - 1] + 1;
	return start >= 0 && end > start && m_source.mid(start, end - start) == m_rendered.mid(from, to - from);
}

bool MarkdownEditor::replace(int start, int end, const QString &text) {
	QScopedValueRollback<bool> guard(m_busy, true);
	if (m_source != m_editor->documentText() || m_editor->send(SCI_GETSELECTIONS) != 1)
		return false;
	const int first = m_source.left(start).toUtf8().size();
	const int last = first + m_source.mid(start, end - start).toUtf8().size();
	if (!m_editor->replaceRangeWithText(first, last, text))
		return false;
	for (auto &item : m_timings)
		if (item.start >= end)
			item.start += text.size() - (end - start);
	for (auto &formula : m_formulas)
		if (formula.start >= end)
			formula.start += text.size() - (end - start);
	m_source.replace(start, end - start, text);
	m_notice->hide();
	return true;
}

void MarkdownEditor::rejectEdit() {
	m_notice->setText(QStringLiteral("未应用修改。请检查文件是否可写，或切换到源码编辑复杂格式。"));
	m_notice->show();
	m_refresh->start(0);
}

void MarkdownEditor::changed(int pos, int removed, int added) {
	if (m_busy || isHidden() || m_reader->isReadOnly())
		return;
	const QString next = m_reader->toPlainText();
	if (next == m_rendered)
		return;
	// IME commits can include unchanged context. Trim it before mapping.
	while (removed && added && pos + removed <= m_rendered.size() && pos + added <= next.size()
		&& m_rendered.at(pos + removed - 1) == next.at(pos + added - 1)) {
		--removed;
		--added;
	}
	int start, end;
	if (!range(pos, pos + removed, start, end) || next.size() != m_rendered.size() + added - removed) {
		rejectEdit();
		return;
	}
	QString inserted = next.mid(pos, added);
	const auto block = m_reader->document()->findBlock(pos);
	const bool code = block.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage);
	if (!code && inserted == QStringLiteral("\n")) {
		if (m_reader->textCursor().currentTable()) {
			rejectEdit();
			return;
		}
		if (auto *list = block.textList()) {
			inserted += list->format().style() == QTextListFormat::ListDecimal
				? QString::number(list->itemNumber(block) + 2) + QStringLiteral(". ")
				: QStringLiteral("- ");
		} else {
			inserted = QStringLiteral("\n\n");
		}
	}
	if (!replace(start, end, inserted)) {
		rejectEdit();
		return;
	}
	m_offsets.remove(pos, removed);
	m_offsets.insert(pos, added, -1);
	for (int i = 0; i < added; ++i)
		m_offsets[pos + i] = start + i + inserted.size() - added;
	for (int i = pos + added; i < m_offsets.size(); ++i) {
		if (m_offsets[i] >= 0)
			m_offsets[i] += inserted.size() - (end - start);
	}
	m_rendered = next;
	for (auto *item : m_items) {
		const int at = item->data(0, Qt::UserRole).toInt();
		if (at == block.position()) {
			item->setText(0, block.text());
			item->setToolTip(0, block.text());
		} else if (at > pos)
			item->setData(0, Qt::UserRole, at + added - removed);
	}
	static const QRegularExpression prefix(QStringLiteral("^(?:#{1,6}|- \\[[ xX]\\]|[-+*>]|[0-9]+[.]) +[^ ]"));
	if (!code && prefix.match(block.text()).hasMatch())
		m_refresh->start(0);
	if (!code && (inserted.endsWith(QLatin1Char('*')) || inserted.endsWith(QLatin1Char('`'))
		|| inserted.endsWith(QLatin1Char(']')) || inserted.endsWith(QLatin1Char(')'))
		|| inserted.endsWith(QLatin1Char('|')) || inserted.endsWith(QLatin1Char('$'))))
		m_refresh->start(350);
}

void MarkdownEditor::format(const QString &marker) {
	const QTextCursor cursor = m_reader->textCursor();
	const bool prefix = marker.isEmpty() || marker.endsWith(QLatin1Char(' '));
	int from = prefix ? cursor.block().position() : cursor.selectionStart();
	int to = prefix ? from : cursor.selectionEnd();
	// Emphasis delimiters must touch the text, even for a drag including spaces.
	if (!prefix && marker != QStringLiteral("`")) {
		while (from < to && m_rendered.at(from).isSpace())
			++from;
		while (to > from && m_rendered.at(to - 1).isSpace())
			--to;
	}
	int start, end;
	if (!prefix && from == to) {
		m_notice->setText(QStringLiteral("请先选中需要设置格式的文字。"));
		m_notice->show();
		return;
	}
	if ((!prefix && cursor.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage))
		|| !range(from, to, start, end)) {
		rejectEdit();
		return;
	}
	QString replacement;
	if (prefix) {
		if (cursor.currentTable() || cursor.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage)) {
			rejectEdit();
			return;
		}
		const int line = start == 0 ? 0 : m_source.lastIndexOf('\n', start - 1) + 1;
		static const QRegularExpression pattern(QStringLiteral("^(?:#{1,6}|- \\[[ xX]\\]|[-+*>]|[0-9]+[.]) +"));
		const auto match = pattern.match(m_source.mid(line));
		start = line;
		end = line + (match.hasMatch() ? match.capturedLength() : 0);
		replacement = marker;
	} else {
		const int count = marker.size();
		const QString selected = m_source.mid(start, end - start);
		if (marker == QStringLiteral("*") && start >= 2 && m_source.mid(start - 2, 2) == QStringLiteral("**")
			&& m_source.mid(end, 2) == QStringLiteral("**")) {
			replacement = QStringLiteral("_") + selected + QStringLiteral("_");
		} else if (start >= count && m_source.mid(start - count, count) == marker
			&& m_source.mid(end, count) == marker) {
			start -= count;
			end += count;
			replacement = selected;
		} else {
			replacement = marker + selected + marker;
		}
	}
	if (!replace(start, end, replacement)) {
		rejectEdit();
		return;
	}
	refresh(m_theme);
	if (!prefix) {
		QTextCursor after(m_reader->document());
		after.setPosition(qMin(to, m_reader->document()->characterCount() - 1));
		m_reader->setTextCursor(after);
		m_reader->setCurrentCharFormat(QTextCharFormat());
	}
	focusText();
}

// Convert register cards for display only. Mask tags at their original offsets
// so an edit after a card cannot accidentally match text in a style attribute.
QString MarkdownEditor::displaySource(QList<QPair<QString, QString>> &tables) {
	m_searchable = m_source;
	QString result;
	m_formulas.clear();
	m_timings.clear();
	// Equal-length masks keep the source offsets for math, links and HTML intact.
	QString masked = m_source;
	static const QRegularExpression block(R"((?m)^ {0,3}(\x60{3,}|~{3,})[ \t]*([^\r\n]*)\r?\n([\s\S]*?)^ {0,3}\1[ \t]*\r?$)");
	auto blocks = block.globalMatch(m_source);
	while (blocks.hasNext() && m_timings.size() < 12) {
		const auto match = blocks.next();
		const auto lang = match.captured(2).trimmed().toLower();
		if (lang != "wavedrom" && lang != "wavejson") continue;
		svdiag::Wave wave;
		QVector<svdiag::Page> pages;
		if (!wave.parse(match.captured(3).toUtf8()).isEmpty() ||
			!svdiag::readDiagram(wave.drawio(), pages).isEmpty() || pages.isEmpty()) continue;
		auto image = pages.first().raster(1600, 900);
		if (image.isNull()) continue;
		const auto marker = QUuid::createUuid().toString(QUuid::Id128).left(16);
		const int start = match.capturedStart();
		const int length = match.capturedLength();
		m_timings.append(Timing{marker, match.captured(), start, int(match.capturedStart(3)) - start,
			int(match.capturedLength(3)), image});
		masked.replace(start, length, ("\n\n" + marker + "\n\n").leftJustified(length, ' '));
		m_searchable.replace(start, length, QString(length, ' '));
	}
	static const QRegularExpression tags(R"rx(<(/?)(div|span|a|table)\b[^>]*>|(?<![\\$])(\$\$[\s\S]{1,4096}?(?<!\\)\$\$|\$(?![\s$])(?:\\[^\n]|[^$\\\n])+(?<!\s)\$(?![\d$])))rx", QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression href(R"rx(href\s*=\s*["']([^"']+)["'])rx", QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression fence(R"((?:^|\n) {0,3}(`{3,}|~{3,})[^\n]*)");
	auto fences = fence.globalMatch(masked);
	auto next = fences.hasNext() ? fences.next() : QRegularExpressionMatch();
	QString delimiter;
	int last = 0, depth = 0;
	QStringList cells;
	auto matches = tags.globalMatch(masked);
	while (matches.hasNext()) {
		auto tag = matches.next();
		while (next.hasMatch() && next.capturedStart() < tag.capturedStart()) {
			if (delimiter.isEmpty())
				delimiter = next.captured(1);
			else if (next.captured(1).startsWith(delimiter))
				delimiter.clear();
			next = fences.hasNext() ? fences.next() : QRegularExpressionMatch();
		}
		if (!delimiter.isEmpty())
			continue;
		const int lineBegin = tag.capturedStart() ? masked.lastIndexOf('\n', tag.capturedStart() - 1) + 1 : 0;
		if (masked.mid(lineBegin, tag.capturedStart() - lineBegin).count('`') % 2)
			continue;
		const int start = tag.capturedStart();
		if (start < last)
			continue;
		const QString content = masked.mid(last, start - last);
		const QString name = tag.captured(2).toLower();
		const bool closing = !tag.captured(1).isEmpty();
		if (!tag.captured(3).isEmpty()) {
			if (depth || tag.capturedLength() > 4096 || m_formulas.size() >= 256)
				continue;
			const auto raw = tag.captured();
			const bool display = raw.startsWith("$$");
			const auto marker = QUuid::createUuid().toString(QUuid::WithoutBraces);
			m_formulas.append(Formula{marker, raw, start, display});
			result += content + (display ? "\n\n" + marker + "\n\n" : marker);
			m_searchable.replace(start, raw.size(), QString(raw.size(), ' '));
			last = tag.capturedEnd();
			continue;
		}
		if (name == "table") {
			if (closing || depth || !masked.mid(lineBegin, start - lineBegin).trimmed().isEmpty())
				continue;
			static const QRegularExpression endTag(R"(</?table\b[^>]*>)", QRegularExpression::CaseInsensitiveOption);
			const auto end = endTag.match(masked, tag.capturedEnd());
			if (!end.hasMatch() || !end.captured().startsWith("</")
				|| (next.hasMatch() && next.capturedStart() < end.capturedStart()))
				continue;
			// Rebuild only structural markup. Never forward styles, URLs or arbitrary HTML.
			static const QRegularExpression element(R"(<(/?)([a-zA-Z0-9]+)\b[^>]*>)");
			static const QRegularExpression span(R"rx(\s(rowspan|colspan)\s*=\s*["']?(\d+)\b)rx",
				QRegularExpression::CaseInsensitiveOption);
			const QString raw = masked.mid(start, end.capturedEnd() - start);
			auto parts = element.globalMatch(raw);
			QString html;
			int offset = 0;
			while (parts.hasNext()) {
				const auto part = parts.next();
				html += raw.mid(offset, part.capturedStart() - offset).replace("<", "&lt;");
				offset = part.capturedEnd();
				m_searchable.replace(start + part.capturedStart(), part.capturedLength(), QString(part.capturedLength(), ' '));
				const auto kind = part.captured(2).toLower();
				if (!QStringLiteral("|table|thead|tbody|tfoot|tr|th|td|p|br|b|strong|i|em|").contains("|" + kind + "|"))
					continue;
				html += "<" + part.captured(1) + kind;
				if (part.captured(1).isEmpty() && (kind == "td" || kind == "th")) {
					auto attrs = span.globalMatch(part.captured());
					while (attrs.hasNext()) {
						const auto attr = attrs.next();
						const int value = attr.captured(2).toInt();
						if (value > 1 && value <= 1000)
							html += " " + attr.captured(1).toLower() + "=\"" + QString::number(value) + "\"";
					}
				}
				html += ">";
			}
			const QString marker = QUuid::createUuid().toString(QUuid::WithoutBraces);
			tables.append(qMakePair(marker, html));
			result += content + "\n\n" + marker + "\n\n";
			last = end.capturedEnd();
			continue;
		}
		if (!depth)
			result += content;
		else if (!content.trimmed().isEmpty())
			cells << content.trimmed();
		m_searchable.replace(start, tag.capturedLength(), QString(tag.capturedLength(), ' '));
		last = tag.capturedEnd();
		if (name == "div") {
			if (!closing)
				++depth;
			else if (depth && --depth == 0) {
				result += "\n\n";
				if (cells.size() == 6 && cells[2].startsWith("Address", Qt::CaseInsensitive)
					&& cells[4].startsWith("Reset", Qt::CaseInsensitive)) {
					for (auto &cell : cells)
						cell.replace("|", "\\|");
					result += "| " + cells[0] + " | " + cells[1] + " |\n|---|---|\n| "
						+ cells[2] + " | " + cells[3] + " |\n| " + cells[4] + " | " + cells[5] + " |";
				} else
					result += cells.join("\n\n");
				result += "\n\n";
				cells.clear();
			}
		} else if (!depth && name == "a") {
			if (!closing) {
				auto link = href.match(tag.captured());
				if (link.hasMatch()) {
					cells << link.captured(1);
					result += '[';
				}
			} else if (!cells.isEmpty())
				result += "](" + cells.takeLast() + ")";
		}
	}
	if (depth) {
		tables.clear();
		m_formulas.clear();
		m_timings.clear();
		m_searchable = m_source;
		return m_source;
	}
	return result + masked.mid(last);
}

void MarkdownEditor::jumpTo(const QString &fragment) {
	auto slug = [](QString value) {
		return value.toLower().trimmed().remove(QRegularExpression("[^\\p{L}\\p{N}_ -]")).replace(' ', '-');
	};
	for (auto *item : m_items) {
		if (slug(item->text(0)) != slug(fragment) && !item->text(0).endsWith(" " + fragment, Qt::CaseInsensitive))
			continue;
		QTextCursor cursor(m_reader->document());
		cursor.setPosition(item->data(0, Qt::UserRole).toInt());
		m_reader->setTextCursor(cursor);
		m_reader->ensureCursorVisible();
		return;
	}
	m_notice->setText("找不到标题：" + fragment);
	m_notice->show();
}

void MarkdownEditor::follow(const QString &href) {
	const QUrl url(href);
	m_notice->hide();
	if (url.isValid() && (url.scheme() == "https" || url.scheme() == "http") && !url.host().isEmpty()) {
		if (QDesktopServices::openUrl(url))
			return;
	} else if (url.isRelative() && url.authority().isEmpty() && !QDir::isAbsolutePath(url.path())) {
		if (url.path().isEmpty()) {
			jumpTo(url.fragment(QUrl::FullyDecoded));
			return;
		}
		const QFileInfo target(QFileInfo(m_editor->filePath()).absoluteDir(), url.path());
		if (target.isFile()) {
			const QString ext = target.suffix().toLower();
			if (QStringList{"md","markdown","mdown","txt","sv","svh","v","vh"}.contains(ext)) {
				emit openDocument(target.canonicalFilePath(), url.fragment(QUrl::FullyDecoded));
				return;
			}
			if (QStringList{"pdf", "png", "svg", "xlsx", "csv", "drawio", "wavejson", "wavedrom", "vcd", "fst"}.contains(ext)
				&& target.canonicalFilePath().endsWith("." + ext, Qt::CaseInsensitive)) {
				emit openDocument(target.canonicalFilePath(), {});
				return;
			}
		}
	}
	m_notice->setText("无法打开链接：" + href);
	m_notice->show();
}

void MarkdownEditor::insertMarkup(const QString &kind) {
	if (m_editor->documentText() != m_source)
		refresh(m_theme);
	const auto cursor = m_reader->textCursor();
	int start, end;
	if (!range(cursor.selectionStart(), cursor.selectionEnd(), start, end) || cursor.currentTable()) {
		rejectEdit();
		return;
	}
	const QString selected = cursor.selectedText();
	QString text;
	if (kind == "链接" || kind == "图片") {
		const QDir dir = QFileInfo(m_editor->filePath()).absoluteDir();
		QString url;
		if (kind == "图片") {
			const auto file = QFileDialog::getOpenFileName(this, kind, dir.path(), "图片 (*.png *.jpg *.jpeg *.gif *.bmp)");
			if (file.isEmpty())
				return;
			url = dir.relativeFilePath(QFileInfo(file).canonicalFilePath());
			if (url.startsWith("../")) {
				m_notice->setText("请选择文档目录或子目录中的图片。");
				m_notice->show();
				return;
			}
			text += '!';
		} else {
			url = QInputDialog::getText(this, kind, "网址、相对路径或 #标题").trimmed();
			if (url.isEmpty())
				return;
		}
		text += "[" + (selected.isEmpty() ? kind : selected) + "](" + url.replace(" ", "%20") + ")";
	} else if (kind == "行内公式" || kind == "独立公式") {
		const bool block = kind == "独立公式";
		auto formula = QInputDialog::getMultiLineText(this, kind, "LaTeX（不含外层美元符号）",
			QString(selected).replace(QChar::ParagraphSeparator, '\n')).trimmed();
		if (formula.isEmpty())
			return;
		text = block ? "\n\n$$\n" + formula + "\n$$\n\n" : "$" + formula.replace('\n', ' ') + "$";
	} else if (kind == "时序图") {
		QByteArray json;
		if (!svdiag::editWave(this, json)) return;
		text = "\n\n~~~wavedrom\n" + QString::fromUtf8(json).trimmed() + "\n~~~\n\n";
	} else if (kind == "代码块") {
		text = "\n\n```sv\n" + selected + "\n```\n\n";
	} else {
		start = end;
		text = kind == "表格" ? "\n\n| 名称 | 说明 |\n| --- | --- |\n| 字段 | 内容 |\n\n" : "\n\n---\n\n";
	}
	if (!replace(start, end, text)) {
		rejectEdit();
		return;
	}
	refresh(m_theme);
	focusText();
}

void MarkdownEditor::setOpenFiles(const QStringList &files) {
	if (files == m_paths)
		return;
	m_paths = files;
	m_files->setRootIndex(QModelIndex());
	m_files->clear();
	QHash<QString, QTreeWidgetItem *> folders;
	for (const QString &file : files) {
		auto *parent = m_files->invisibleRootItem();
		QString key;
		const auto parts = QDir::fromNativeSeparators(file).split('/', Qt::SkipEmptyParts);
		for (int i = 0; i + 1 < parts.size(); ++i) {
			key += "/" + parts[i];
			if (!folders.contains(key))
				folders.insert(key, new QTreeWidgetItem(parent, QStringList{parts[i]}));
			parent = folders.value(key);
		}
		auto *item = new QTreeWidgetItem(parent, QStringList{QFileInfo(file).fileName()});
		item->setData(0, Qt::UserRole, file);
		item->setToolTip(0, file);
		if (file == m_editor->filePath())
			m_files->setCurrentItem(item);
	}
	auto *root = m_files->invisibleRootItem();
	QModelIndex index;
	while (root->childCount() == 1 && root->child(0)->childCount() == 1
		&& root->child(0)->child(0)->childCount()) {
		index = m_files->model()->index(0, 0, index);
		root = root->child(0);
	}
	m_files->setRootIndex(index);
	m_files->expandAll();
}
}
