// Python 关键字 / 内置标识符表：通过 SCI_SETKEYWORDS 注入 Lexilla 的 python 词法器。
//
// 实测前提（third_party/lexilla/lexers/LexPython.cxx）：
//   - 表 0（Keywords）决定 SCE_P_WORD；同时是 class/def 名字着色的前提——只有 "class"/"def"
//     先从表 0 命中，其后的标识符才会被标成 SCE_P_CLASSNAME / SCE_P_DEFNAME。
//   - 表 1（Highlighted identifiers）对应 SCE_P_WORD2，用于内置函数、内建异常与模块级常量。
//   - 词法器不自带默认关键字：不注入时只剩注释/字符串/数字/运算符有颜色。
//   - match/case 是软关键字，词法器按后随字符决定是否按关键字着色（`match = 1` 不算）。
//
// 覆盖 Python 3.12 的常用面：内置函数与类型、内建异常、模块级常量。
// self/cls 不列入（它们是普通参数名，列入会在每个方法里整片着色）。
#pragma once

namespace svedit::python {

inline constexpr char kPythonKeywords[] =
	"False None True and as assert async await break class continue def del elif else except "
	"finally for from global if import in is lambda nonlocal not or pass raise return try "
	"while with yield match case";

inline constexpr char kPythonBuiltins[] =
	// 内置函数与类型
	"abs aiter all anext any ascii bin bool breakpoint bytearray bytes callable chr "
	"classmethod compile complex delattr dict dir divmod enumerate eval exec filter float "
	"format frozenset getattr globals hasattr hash help hex id input int isinstance "
	"issubclass iter len list locals map max memoryview min next object oct open ord pow "
	"print property range repr reversed round set setattr slice sorted staticmethod str sum "
	"super tuple type vars zip __import__ "
	// 内建异常（BaseException 派生的常用名）
	"BaseException BaseExceptionGroup Exception ExceptionGroup GeneratorExit KeyboardInterrupt "
	"SystemExit ArithmeticError AssertionError AttributeError BufferError EOFError ImportError "
	"ModuleNotFoundError LookupError IndexError KeyError MemoryError NameError "
	"NotImplementedError OSError EnvironmentError IOError BlockingIOError ChildProcessError "
	"ConnectionError BrokenPipeError ConnectionAbortedError ConnectionRefusedError "
	"ConnectionResetError FileExistsError FileNotFoundError InterruptedError IsADirectoryError "
	"NotADirectoryError PermissionError ProcessLookupError TimeoutError ReferenceError "
	"RuntimeError RecursionError SyntaxError IndentationError TabError SystemError TypeError "
	"ValueError UnicodeError UnicodeDecodeError UnicodeEncodeError UnicodeTranslateError "
	"Warning BytesWarning DeprecationWarning EncodingWarning FutureWarning ImportWarning "
	"PendingDeprecationWarning ResourceWarning RuntimeWarning SyntaxWarning UnicodeWarning "
	"UserWarning "
	// 模块级常量
	"NotImplemented Ellipsis __name__ __file__ __doc__ __dict__ __all__ __version__";

} // namespace svedit::python
