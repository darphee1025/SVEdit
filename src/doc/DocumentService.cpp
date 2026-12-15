#include "doc/DocumentService.h"

#include "compat/QtCompat.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <sys/stat.h>

namespace svedit {

namespace {

QString describeIoError(QIODevice &device, const QString &path) {
	QString detail = device.errorString();
	if (detail.isEmpty())
		detail = QStringLiteral("I/O 错误");
	return QStringLiteral("%1（%2）").arg(detail, path);
}

/// 统计三种换行序列的数量。
void countLineEndings(const QByteArray &body, int &crlf, int &lfOnly, int &crOnly) {
	crlf = 0;
	lfOnly = 0;
	crOnly = 0;
	for (qsizetype i = 0; i < body.size(); ++i) {
		if (body.at(i) == '\r') {
			if (i + 1 < body.size() && body.at(i + 1) == '\n') {
				++crlf;
				++i;
			} else {
				++crOnly;
			}
		} else if (body.at(i) == '\n') {
			++lfOnly;
		}
	}
}

} // namespace

DocumentService::DocumentService(QObject *parent)
	: QObject(parent) {
}

bool DocumentService::waveformPath(const QString &path) {
	return path.endsWith(".vcd", Qt::CaseInsensitive) || path.endsWith(".fst", Qt::CaseInsensitive);
}

bool DocumentService::binaryPreviewPath(const QString &path) {
	return waveformPath(path) || path.endsWith(".drawio", Qt::CaseInsensitive) || path.endsWith(".drawio.xml", Qt::CaseInsensitive)
		|| path.endsWith(".xlsx", Qt::CaseInsensitive) || path.endsWith(".pdf", Qt::CaseInsensitive) || path.endsWith(".png", Qt::CaseInsensitive);
}

void DocumentService::setDirty(bool dirty) {
	if (m_dirty == dirty)
		return;
	m_dirty = dirty;
	emit dirtyChanged(m_dirty);
}

void DocumentService::markClean() {
	setDirty(false);
}

bool DocumentService::mayOverwrite(const QString &path) const {
	return !m_undecodablePaths.contains(path);
}

ExternalCheck DocumentService::checkExternal() const {
	ExternalCheck check;
	if (m_filePath.isEmpty() || m_baselineHash.isEmpty()) {
		check.detail = QStringLiteral("没有可对比的磁盘基准");
		return check;
	}
	check.checked = true;

	const QFileInfo info(m_filePath);
	if (!info.exists()) {
		check.missing = true;
		check.changed = true;
		check.detail = QStringLiteral("文件已被外部删除: %1").arg(m_filePath);
		return check;
	}
	// 界面会周期性轮询所有打开文档：stat 与基准一致就直接返回，不做整文件读取。
	const qint64 statMtime = info.lastModified().toMSecsSinceEpoch();
	const qint64 statSize = info.size();
	if (statMtime == m_baselineMtimeMs && statSize == m_baselineSize)
		return check;
	if (waveformPath(m_filePath)) {
		check.changed = true;
		check.diskHash = QByteArray::number(statSize) + ":" + QByteArray::number(statMtime);
		check.detail = QStringLiteral("波形文件已更新");
		return check;
	}

	QFile file(m_filePath);
	if (!file.open(QIODevice::ReadOnly)) {
		check.detail = QStringLiteral("无法读取磁盘版本: %1").arg(file.errorString());
		return check;
	}
	const QByteArray raw = file.readAll();
	if (file.error() != QFileDevice::NoError) {
		// 读取中途 I/O 失败：无法确认磁盘状态，保守地视为已变化，
		// 由保存流程弹出冲突对话框而不是直接覆盖。
		check.changed = true;
		check.detail = QStringLiteral("读取磁盘版本不完整: %1").arg(file.errorString());
		return check;
	}
	file.close();

	const QByteArray hash = QCryptographicHash::hash(raw, QCryptographicHash::Sha256);
	check.diskHash = hash;
	const bool contentDiffers = (hash != m_baselineHash);

	check.changed = contentDiffers;
	check.touchedOnly = !contentDiffers;
	if (contentDiffers) {
		check.detail = QStringLiteral("磁盘内容已变化（%1 字节 → %2 字节）")
			.arg(m_baselineSize).arg(raw.size());
	} else {
		check.detail = QStringLiteral("时间戳变化但内容相同");
		// 内容已核对一致：把 stat 基准对齐到磁盘现状，避免之后每轮轮询都重复读哈希。
		m_baselineMtimeMs = statMtime;
		m_baselineSize = statSize;
	}
	return check;
}

QByteArray DocumentService::encode(const QString &text, LineEnding eol, bool bom, bool trailingNewlineMissing) {
	QByteArray utf8 = text.toUtf8();

	// 内存文本按约定使用 LF；先归一再转换，避免产生 CRCRLF。
	utf8.replace("\r\n", "\n");
	if (eol == LineEnding::CrLf)
		utf8.replace("\n", "\r\n");
	else if (eol == LineEnding::Cr)
		utf8.replace("\n", "\r");

	// 截掉编辑器补上的结尾换行时必须按行尾序列长度截：
	// CRLF 只 chop(1) 会留下孤立的 '\r'，CR-only 则永远不满足 endsWith('\n')。
	if (trailingNewlineMissing) {
		if (eol == LineEnding::CrLf && utf8.endsWith("\r\n"))
			utf8.chop(2);
		else if (utf8.endsWith('\n') || utf8.endsWith('\r'))
			utf8.chop(1);
	}

	if (bom)
		utf8.prepend("\xEF\xBB\xBF");

	return utf8;
}

PreparedLoad DocumentService::prepareLoad(const QString &path,
	bool allowLossy) {
	PreparedLoad out;
	out.path = path;
	LoadReport &report = out.report;
	if (path.endsWith(".fsdb", Qt::CaseInsensitive)) {
		report.error = QStringLiteral("FSDB 请通过项目波形面板调用 nWave 打开");
		return out;
	}

	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		report.error = QStringLiteral("无法打开文件: %1").arg(describeIoError(file, path));
		return out;
	}
	// Only the independent reader should load multi-GB simulation data.
	if (waveformPath(path)) {
		report.bytes = file.size();
		report.fileEmpty = report.bytes == 0;
		out.mtimeMs = file.fileTime(QFileDevice::FileModificationTime).toMSecsSinceEpoch();
		report.ok = true;
		return out;
	}
	const QByteArray raw = file.readAll();
	if (file.error() != QFileDevice::NoError) {
		// 部分读取的内容可能是合法 UTF-8 前缀，不能当完整文件加载并设基准；
		// 保持原状态（含上次成功的行尾/BOM 记录），不覆盖 m_loadReport。
		report.error = QStringLiteral("读取不完整，已放弃加载以免破坏原内容: %1")
			.arg(describeIoError(file, path));
		return out;
	}
	out.mtimeMs = file.fileTime(QFileDevice::FileModificationTime).toMSecsSinceEpoch();
	file.close();
	out.raw = raw;

	report.bytes = raw.size();
	report.fileEmpty = raw.isEmpty();
	// Media tabs share disk baselines and session paths, never a text buffer.
	if (binaryPreviewPath(path)) {
		report.ok = true;
		return out;
	}

	QByteArray body = raw;
	if (body.startsWith("\xEF\xBB\xBF")) {
		report.hadBom = true;
		body.remove(0, 3);
	}

	bool validUtf8 = false;
	QString text = compat::utf8Decode(body, &validUtf8);
	if (!validUtf8) {
		if (!allowLossy) {
			report.error = QStringLiteral("文件不是有效的 UTF-8 文本，已拒绝加载以避免破坏原内容: %1").arg(path);
			out.undecodable = true;
			return out;
		}
		// 只读降级视图：合法部分正常显示，坏字节显示为 U+FFFD；保存仍被 mayOverwrite 拦住。
		report.lossy = true;
		report.encodingIssues = scanInvalidUtf8(body, &report.encodingIssuesTruncated);
		text = QString::fromUtf8(body);
	}

	int crlf = 0;
	int lfOnly = 0;
	int crOnly = 0;
	countLineEndings(body, crlf, lfOnly, crOnly);

	if (crlf >= lfOnly && crlf >= crOnly && crlf > 0)
		report.lineEnding = LineEnding::CrLf;
	else if (crOnly > lfOnly)
		report.lineEnding = LineEnding::Cr;
	else
		report.lineEnding = LineEnding::Lf;

	// 内存文本统一 LF：光标与选区位置语义只有一套，保存时再按记录还原。
	text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
	text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
	out.text = text;

	report.ok = true;
	report.decodedAsUtf8 = validUtf8;
	report.trailingNewlineMissing = !text.isEmpty() && !text.endsWith(QLatin1Char('\n'));
	return out;
}

LoadReport DocumentService::applyLoad(const PreparedLoad &prepared, QString *outText) {
	if (!prepared.report.ok) {
		if (prepared.undecodable) {
			m_undecodablePaths.insert(prepared.path);
			m_lossyBody.clear();
		}
		return prepared.report;
	}
	QByteArray body = prepared.raw;
	if (prepared.report.hadBom && body.startsWith("\xEF\xBB\xBF"))
		body.remove(0, 3);
	m_lossyBody = prepared.report.lossy ? body : QByteArray();
	if (prepared.report.lossy)
		m_undecodablePaths.insert(prepared.path);
	m_filePath = prepared.path;
	m_loadReport = prepared.report;
	m_baselineHash = QCryptographicHash::hash(prepared.raw, QCryptographicHash::Sha256);
	m_baselineSize = prepared.report.bytes;
	m_baselineMtimeMs = prepared.mtimeMs;
	if (prepared.report.decodedAsUtf8)
		m_undecodablePaths.remove(prepared.path);
	if (outText)
		*outText = prepared.text;
	setDirty(false);
	return prepared.report;
}

LoadReport DocumentService::load(const QString &path, QString *outText, bool allowLossy) {
	return applyLoad(prepareLoad(path, allowLossy), outText);
}

bool DocumentService::adoptDiskBaseline() {
	if (waveformPath(m_filePath))
		return false;
	// 崩溃恢复等未经 load() 直接填充文本的文档：从磁盘字节建立比对基准与
	// 行尾/BOM 记录，内存文本与脏状态不受影响。失败时基准保持为空。
	if (m_filePath.isEmpty())
		return false;
	QFile file(m_filePath);
	if (!file.open(QIODevice::ReadOnly))
		return false;
	const QByteArray raw = file.readAll();
	if (file.error() != QFileDevice::NoError)
		return false;
	const qint64 mtime = file.fileTime(QFileDevice::FileModificationTime).toMSecsSinceEpoch();
	file.close();

	LoadReport report;
	report.ok = true;
	report.bytes = raw.size();
	report.fileEmpty = raw.isEmpty();
	QByteArray body = raw;
	if (body.startsWith("\xEF\xBB\xBF")) {
		report.hadBom = true;
		body.remove(0, 3);
	}
	bool validUtf8 = false;
	compat::utf8Decode(body, &validUtf8);
	report.decodedAsUtf8 = validUtf8;
	int crlf = 0;
	int lfOnly = 0;
	int crOnly = 0;
	countLineEndings(body, crlf, lfOnly, crOnly);
	if (crlf >= lfOnly && crlf >= crOnly && crlf > 0)
		report.lineEnding = LineEnding::CrLf;
	else if (crOnly > lfOnly)
		report.lineEnding = LineEnding::Cr;
	else
		report.lineEnding = LineEnding::Lf;
	// CR-only 文件的结尾是 '\r'，同样属于“有结尾换行”；只认 '\n' 会在
	// 恢复后保存时把最后一个 CR 当编辑器补的换行截掉。
	report.trailingNewlineMissing = !body.isEmpty()
		&& !body.endsWith('\n') && !body.endsWith('\r');

	m_loadReport = report;
	m_baselineHash = QCryptographicHash::hash(raw, QCryptographicHash::Sha256);
	m_baselineSize = raw.size();
	m_baselineMtimeMs = mtime;
	return true;
}

bool DocumentService::save(const QString &path, const QString &text, QString *error, bool force,
	QString *warning) {
	if (warning)
		warning->clear();
	if (binaryPreview() || binaryPreviewPath(path)) {
		if (error)
			*error = QStringLiteral("不能将文本写入只读预览文件");
		return false;
	}
	if (!mayOverwrite(path)) {
		if (error)
			*error = QStringLiteral("该文件上次未能按 UTF-8 可靠解码，已禁止覆写；请先用“修复编码问题…”处理: %1").arg(path);
		return false;
	}

	// 原子保存会替换目录中的条目；若只检查目录权限会绕过只读文件/Perforce 的签出语义。
	const QFileInfo target(path);
	if (target.exists() && !target.isWritable()) {
		if (error)
			*error = QStringLiteral("文件只读，未保存：%1").arg(path);
		return false;
	}

	// 外部修改保护：磁盘版本与基准不一致时，未经显式确认不得覆盖
	if (!force && path == m_filePath) {
		const ExternalCheck external = checkExternal();
		if (external.changed) {
			if (error)
				*error = QStringLiteral("磁盘版本已变化，未覆盖：%1").arg(external.detail);
			return false;
		}
	}

	// 硬链接策略：QSaveFile 是"临时文件 + rename"，会换掉 inode，从而断开硬链接
	// （实测：保存后原文件与新名字 inode 不同，其他名字仍是旧内容）。软链接则是写穿，
	// 链接本身保留。原子性优先于硬链接，但必须让用户知道链接已断开。
	quint64 hardLinks = 0;
	{
		struct stat before;
		if (::stat(QFile::encodeName(path).constData(), &before) == 0 && before.st_nlink > 1)
			hardLinks = static_cast<quint64>(before.st_nlink);
	}

	// QSaveFile：同目录临时文件 + 替换，失败或 cancelWriting() 时保留原文件内容。
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly)) {
		if (error)
			*error = QStringLiteral("无法写入: %1").arg(describeIoError(file, path));
		return false;
	}

	const QByteArray bytes = encode(text, m_loadReport.lineEnding, m_loadReport.hadBom,
		m_loadReport.trailingNewlineMissing);

	if (file.write(bytes) != bytes.size()) {
		if (error)
			*error = QStringLiteral("写入不完整，原文件未修改: %1").arg(describeIoError(file, path));
		file.cancelWriting();
		return false;
	}

	// 提交前复查磁盘哈希，把"外部修改检查→替换"之间的窗口收窄到一次读盘；
	// 复查读失败不拦保存（瞬时 I/O 抖动不应让保存永远失败），交给冲突对话框兜底。
	if (!force && path == m_filePath && !m_baselineHash.isEmpty()) {
		QFile disk(path);
		if (disk.open(QIODevice::ReadOnly) && disk.error() == QFileDevice::NoError) {
			const QByteArray current = disk.readAll();
			disk.close();
			if (QCryptographicHash::hash(current, QCryptographicHash::Sha256) != m_baselineHash) {
				if (error)
					*error = QStringLiteral("保存期间磁盘版本被外部修改，未覆盖，请重新确认: %1").arg(path);
				file.cancelWriting();
				return false;
			}
		}
	}

	if (!file.commit()) {
		if (error)
			*error = QStringLiteral("保存失败，原文件未修改: %1").arg(describeIoError(file, path));
		file.cancelWriting();
		return false;
	}

	if (hardLinks > 1 && warning) {
		*warning = QStringLiteral(
			"该文件原有 %1 个硬链接：原子保存已把它换成新文件，其他名字仍指向旧内容。"
			"若需要保持链接关系，请改用同一 inode 的写入方式（当前版本为保证失败不损坏原文件，不做就地写入）。")
			.arg(hardLinks);
	}

	m_filePath = path;
	m_loadReport.bytes = static_cast<qint64>(bytes.size());
	m_baselineHash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
	m_baselineSize = bytes.size();
	m_baselineMtimeMs = QFileInfo(path).fileTime(QFileDevice::FileModificationTime).toMSecsSinceEpoch();
	setDirty(false);
	return true;
}

bool DocumentService::saveCurrent(const QString &text, QString *error, bool force, QString *warning) {
	if (m_filePath.isEmpty()) {
		if (error)
			*error = QStringLiteral("文档尚未关联文件路径");
		return false;
	}
	return save(m_filePath, text, error, force, warning);
}

bool DocumentService::repairAndSave(const QVector<EncodingRepairEdit> &edits,
	const QString &backupPath, QString *error, bool force, QString *warning) {
	if (warning)
		warning->clear();
	if (m_filePath.isEmpty()) {
		if (error)
			*error = QStringLiteral("文档尚未关联文件路径");
		return false;
	}
	if (!isLossy() || m_lossyBody.isEmpty()) {
		if (error)
			*error = QStringLiteral("当前文档没有可修复的非 UTF-8 字节");
		return false;
	}

	const QFileInfo target(m_filePath);
	if (target.exists() && !target.isWritable()) {
		if (error)
			*error = QStringLiteral("文件只读，未修复：%1").arg(m_filePath);
		return false;
	}

	const ExternalCheck external = checkExternal();
	if (!force && external.changed) {
		if (error) {
			*error = external.missing
				? QStringLiteral("磁盘文件已不存在，未修复：%1").arg(m_filePath)
				: QStringLiteral("磁盘版本已变化，未覆盖：%1").arg(external.detail);
		}
		return false;
	}

	const EncodingRepairResult repaired = repairInvalidUtf8(m_lossyBody, edits);
	if (!repaired.ok) {
		if (error)
			*error = repaired.error;
		return false;
	}

	QByteArray raw;
	if (m_loadReport.hadBom)
		raw += "\xEF\xBB\xBF";
	raw += repaired.bytes;

	if (!backupPath.isEmpty()) {
		const QFileInfo backupInfo(backupPath);
		if (backupInfo.absoluteFilePath() == target.absoluteFilePath()) {
			if (error)
				*error = QStringLiteral("备份路径不能与原文件相同");
			return false;
		}
		if (backupInfo.exists()) {
			if (error)
				*error = QStringLiteral("备份文件已存在，未覆盖：%1").arg(backupPath);
			return false;
		}
		QSaveFile backup(backupPath);
		if (!backup.open(QIODevice::WriteOnly)) {
			if (error)
				*error = QStringLiteral("无法写入备份：%1").arg(describeIoError(backup, backupPath));
			return false;
		}
		const QByteArray original = (m_loadReport.hadBom
			? QByteArray("\xEF\xBB\xBF") + m_lossyBody : m_lossyBody);
		if (backup.write(original) != original.size() || !backup.commit()) {
			if (error)
				*error = QStringLiteral("备份写入失败，原文件未修改：%1").arg(backupPath);
			backup.cancelWriting();
			return false;
		}
	}

	// 与普通保存一致：原子替换会断开硬链接，成功但需要让用户知道。
	quint64 hardLinks = 0;
	{
		struct stat before;
		if (::stat(QFile::encodeName(m_filePath).constData(), &before) == 0
			&& before.st_nlink > 1) {
			hardLinks = static_cast<quint64>(before.st_nlink);
		}
	}

	QSaveFile file(m_filePath);
	if (!file.open(QIODevice::WriteOnly)) {
		if (error)
			*error = QStringLiteral("无法写入: %1").arg(describeIoError(file, m_filePath));
		return false;
	}
	if (file.write(raw) != raw.size()) {
		if (error)
			*error = QStringLiteral("写入不完整，原文件未修改: %1")
				.arg(describeIoError(file, m_filePath));
		file.cancelWriting();
		return false;
	}
	if (!force && !m_baselineHash.isEmpty()) {
		QFile disk(m_filePath);
		if (disk.open(QIODevice::ReadOnly) && disk.error() == QFileDevice::NoError) {
			const QByteArray current = disk.readAll();
			disk.close();
			if (QCryptographicHash::hash(current, QCryptographicHash::Sha256) != m_baselineHash) {
				if (error)
					*error = QStringLiteral("修复期间磁盘版本被外部修改，未覆盖，请重新确认: %1")
						.arg(m_filePath);
				file.cancelWriting();
				return false;
			}
		}
	}
	if (!file.commit()) {
		if (error)
			*error = QStringLiteral("修复保存失败，原文件未修改: %1")
				.arg(describeIoError(file, m_filePath));
		file.cancelWriting();
		return false;
	}

	if (hardLinks > 1 && warning) {
		*warning = QStringLiteral(
			"该文件原有 %1 个硬链接：原子保存已把它换成新文件，其他名字仍指向旧内容。")
			.arg(hardLinks);
	}
	m_lossyBody.clear();
	m_undecodablePaths.remove(m_filePath);
	m_loadReport.lossy = false;
	m_loadReport.encodingIssues.clear();
	m_loadReport.encodingIssuesTruncated = false;
	m_loadReport.decodedAsUtf8 = true;
	m_loadReport.bytes = raw.size();
	m_loadReport.fileEmpty = raw.isEmpty();
	m_loadReport.trailingNewlineMissing = !raw.isEmpty()
		&& !raw.endsWith('\n') && !raw.endsWith('\r');
	m_baselineHash = QCryptographicHash::hash(raw, QCryptographicHash::Sha256);
	m_baselineSize = raw.size();
	m_baselineMtimeMs = QFileInfo(m_filePath)
		.fileTime(QFileDevice::FileModificationTime).toMSecsSinceEpoch();
	setDirty(false);
	return true;
}

} // namespace svedit
