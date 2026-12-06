// 大纲端口/信号导航：端口声明定位与“定义→赋值→使用”循环位置计算。
// 纯词法级，不展开宏/generate；注释与字符串先按 HdlStructure 的同一规则抹空。
#pragma once

#include <QString>
#include <QVector>

namespace svedit::analysis {

enum class SignalStepKind {
	Definition,
	Assignment,
	Use,
};

struct SignalStep {
	SignalStepKind kind = SignalStepKind::Use;
	int line = 0;    ///< 0 基
	int column = 0;  ///< UTF-8 字节列
	int length = 0;  ///< UTF-8 字节长度
};

struct PortDefinition {
	bool found = false;
	int line = -1;
	int column = 0;
	int length = 0;
};

/// 找到端口的声明行，优先返回真正带 input/output/inout 的那一行。
/// 兼容 ANSI 单行/多行、非 ANSI 端口表和跨行方向声明。
PortDefinition findPortDefinition(const QString &text, const QString &port, int hintLine);

/// 端口声明的**全部**候选位置，按行序、同一行只留一处：
/// 模块头端口表里出现名字的行（非 ANSI 端口表 / ANSI 声明行）与体内以 input/output/inout
/// 开头的方向声明行。非 ANSI 端口因此有两个候选（端口表行 + `input foo;` 行），
/// 供「反复按跳转到定义在声明位置之间循环」使用；ANSI 端口只有一个候选，行为不变。
/// 方向声明行要求方向关键字是行首第一个词，避免把 `.input(sig)` 这类实例连接算进来。
QVector<SignalStep> portDeclarationCandidates(const QString &text, const QString &port,
	int hintLine);

/// 生成一个信号在 hintLine 所属单元内的循环位置：定义、所有赋值、所有使用。
/// 同一行多个使用会分别列出；没有声明时把第一次出现视为定义。
QVector<SignalStep> signalCycleSteps(const QString &text, const QString &symbol, int hintLine);

QString signalStepLabel(SignalStepKind kind);

} // namespace svedit::analysis
