#include "project/LineReference.h"
#include "project/ProjectFile.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QVector>

namespace svedit::project {

namespace {

struct Token {
	QString text;
	int start = 0;
	int end = 0;
};

QString expandEnvironment(QString text, const QString &projectDir,
	const ProjectConfig *project, QStringList *unresolvedVariables) {
	// 路径不能含 NUL，用它保护 $$，避免递归展开/缺失变量扫描把字面 $ 当成变量。
	const QChar escapedDollar(0);
	QMap<QString, QString> projectEnv = project ? project->env : QMap<QString, QString>();
	for (auto it = projectEnv.begin(); it != projectEnv.end(); ++it)
		it.value().replace(QStringLiteral("$$"), QString(escapedDollar));
	text.replace(QStringLiteral("$$"), QString(escapedDollar));
	EnvExpander expander(projectDir, projectEnv);
	// 项目变量的递归和优先级由加载器处理；额外有界迭代兼容递归的进程变量。
	for (int pass = 0; pass < 8; ++pass) {
		QString expanded = expander.expand(text);
		expanded.replace(QStringLiteral("$$"), QString(escapedDollar));
		if (expanded == text)
			break;
		text = expanded;
	}
	static const QRegularExpression variable(
		QStringLiteral(R"(\$\{([A-Za-z_][A-Za-z0-9_]*)\}|\$([A-Za-z_][A-Za-z0-9_]*))"));
	if (unresolvedVariables) {
		auto matches = variable.globalMatch(text);
		while (matches.hasNext()) {
			const auto match = matches.next();
			const QString name = match.captured(1).isEmpty() ? match.captured(2) : match.captured(1);
			if (!unresolvedVariables->contains(name))
				unresolvedVariables->append(name);
		}
	}
	return text.replace(escapedDollar, QLatin1Char('$'));
}

QString cleanLine(const QString &line) {
	QString out = line;
	bool inQuotes = false;
	QChar quote;
	for (int i = 0; i < out.size(); ++i) {
		const QChar ch = out.at(i);
		if (inQuotes) {
			if (ch == quote)
				inQuotes = false;
			continue;
		}
		if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
			inQuotes = true;
			quote = ch;
			continue;
		}
		if (ch == QLatin1Char('#')) {
			for (int j = i; j < out.size(); ++j)
				out[j] = QLatin1Char(' ');
			break;
		}
		if (ch == QLatin1Char('/') && i + 1 < out.size() && out.at(i + 1) == QLatin1Char('/')) {
			for (int j = i; j < out.size(); ++j)
				out[j] = QLatin1Char(' ');
			break;
		}
	}
	return out;
}

QVector<Token> tokenize(const QString &line) {
	QVector<Token> tokens;
	int i = 0;
	while (i < line.size()) {
		while (i < line.size() && line.at(i).isSpace())
			++i;
		if (i >= line.size())
			break;
		Token token;
		token.start = i;
		QString text;
		bool inQuotes = false;
		QChar quote;
		bool escaped = false;
		while (i < line.size()) {
			const QChar ch = line.at(i);
			if (inQuotes) {
				if (escaped) {
					text += ch;
					escaped = false;
				} else if (ch == QLatin1Char('\\')) {
					escaped = true;
				} else if (ch == quote) {
					inQuotes = false;
				} else {
					text += ch;
				}
				++i;
				continue;
			}
			if (ch.isSpace())
				break;
			if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
				inQuotes = true;
				quote = ch;
				++i;
				continue;
			}
			text += ch;
			++i;
		}
		token.end = i;
		token.text = text;
		if (!token.text.isEmpty())
			tokens.append(token);
	}
	return tokens;
}

bool optionNeedsValue(const QString &text) {
	static const QStringList options{
		QStringLiteral("-f"), QStringLiteral("-F"), QStringLiteral("-v"), QStringLiteral("-y"),
		QStringLiteral("-I"), QStringLiteral("-uvm_home"), QStringLiteral("-base"),
		QStringLiteral("-workspace")
	};
	return options.contains(text);
}

QString optionPath(const Token &token) {
	const QString &text = token.text;
	if (text.startsWith(QLatin1String("+incdir+")))
		return text.mid(8);
	if (text.startsWith(QLatin1String("-I")) && text.size() > 2)
		return text.mid(2);
	for (const QString &prefix : {QStringLiteral("-f="), QStringLiteral("-F="),
		QStringLiteral("-v="), QStringLiteral("-y="), QStringLiteral("-base="),
		QStringLiteral("-workspace="), QStringLiteral("-uvm_home=")}) {
		if (text.startsWith(prefix))
			return text.mid(prefix.size());
	}
	return QString();
}

QString resolvePath(QString path, const QString &baseDir) {
	path = path.trimmed();
	if (path.isEmpty())
		return QString();
	if (path.startsWith(QLatin1String("~/")))
		path = QDir::homePath() + path.mid(1);
	return QDir::cleanPath(QDir(baseDir).absoluteFilePath(path));
}

LineReference referenceForPath(const QString &raw, const QString &baseDir,
	const QString &projectDir, const ProjectConfig *project) {
	LineReference reference;
	QStringList unresolved;
	const QString expanded = expandEnvironment(raw, projectDir, project, &unresolved).trimmed();
	if (expanded.isEmpty() || expanded == QLatin1String("-"))
		return reference;
	reference.unresolvedVariables = unresolved;
	if (expanded.startsWith(QLatin1String("+define+"))
		|| expanded.startsWith(QLatin1String("+libext+"))
		|| expanded.startsWith(QLatin1Char('-'))
		|| expanded.startsWith(QLatin1Char('+')))
		return reference;
	reference.path = resolvePath(expanded, baseDir);
	const QFileInfo info(reference.path);
	reference.exists = info.exists();
	reference.isDirectory = info.isDir();
	const QString lowered = reference.path.toLower();
	reference.isFileList = lowered.endsWith(QLatin1String(".f"))
		|| lowered.endsWith(QLatin1String(".lst"));
	reference.isProject = lowered.endsWith(QLatin1String(".svedit-project"));
	return reference;
}

} // namespace

LineReference referenceAtLine(const QString &documentPath, const QString &lineText,
	int cursorColumn, const QString &baseDirHint, const ProjectConfig *project) {
	LineReference empty;
	const QString clean = cleanLine(lineText);
	const QVector<Token> tokens = tokenize(clean);
	if (tokens.isEmpty())
		return empty;
	const QString documentDir = documentPath.isEmpty()
		? QDir::currentPath() : QFileInfo(documentPath).absolutePath();
	const QString baseDir = baseDirHint.isEmpty() ? documentDir : baseDirHint;
	const QString projectDir = project ? project->projectDir : documentDir;

	const Token *selected = nullptr;
	for (const Token &token : tokens) {
		if (cursorColumn >= token.start && cursorColumn <= token.end) {
			selected = &token;
			break;
		}
	}
	auto resolveToken = [&](const Token &token, int index) -> LineReference {
		if (optionNeedsValue(token.text)) {
			if (index + 1 >= tokens.size())
				return LineReference();
			return referenceForPath(tokens.at(index + 1).text, baseDir, projectDir, project);
		}
		return referenceForPath(token.text, baseDir, projectDir, project);
	};
	if (selected) {
		const int index = static_cast<int>(selected - tokens.constData());
		const QString embedded = optionPath(*selected);
		if (!embedded.isEmpty())
			return referenceForPath(embedded, baseDir, projectDir, project);
		LineReference result = resolveToken(*selected, index);
		if (!result.path.isEmpty())
			return result;
	}
	for (int i = 0; i < tokens.size(); ++i) {
		const QString embedded = optionPath(tokens.at(i));
		LineReference result = embedded.isEmpty()
			? resolveToken(tokens.at(i), i) : referenceForPath(embedded, baseDir, projectDir, project);
		if (!result.path.isEmpty()
			&& (result.exists || result.isFileList || result.isProject
				|| result.path.contains(QLatin1Char('/'))))
			return result;
	}
	return empty;
}

} // namespace svedit::project
