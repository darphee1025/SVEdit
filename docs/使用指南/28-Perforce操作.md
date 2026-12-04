# Perforce 集成

路径映射、只读保护、版本历史、比较与提交。

- “工具 → Perforce 设置”配置路径前缀到 P4CLIENT/P4PORT/P4USER 的映射；路径最长前缀优先。 `P4PASSWD` 只从进程环境继承，不读取、不保存、不显示。

- 只读文件在按键、粘贴、输入法提交、格式化或生成器写入前先询问：p4 edit / 强制可写 / 保持只读。

- 文件树右键可 edit/add/delete/revert、同步到最新版/指定版本或 CL、强制同步、 与服务器最新版比较、查看版本历史；P4 管理下的文件/目录不能直接用文件树移动或删除。多选未纳管文件后执行“添加到 Perforce”会一次处理整份选择中的全部合格文件；同一 client 合并为一条 `p4 add`，不同 client 分组执行，已纳管文件和目录不纳入。

- “版本历史…”列出版本、changelist、操作、日期、提交者、描述及 branch/copy 来源；选择两个 版本后比较，程序读取 `p4 print -q <depot>#<rev>` 内容并用内置比较器展示。

- P4 过滤视图按 changelist 分组，可整组提交；编号 changelist 使用已保存说明，不再附加 `-d`。

## 旧版 p4 与版本历史

- Perforce 多文件提交兼容旧版只接受单个 filespec 的 p4：自动建临时 changelist 后整单提交；提交说明多行输入支持内置拼音。

- P4 文件右键“版本历史…”列出 revision、changelist、操作、日期、提交者与描述（含 branch/copy 来源）；多选恰好两个版本后比较，使用 `p4 print -q <depot>#<rev>` 读取内容并交给内置双栏比较器。

- Perforce 映射可从 `P4CLIENT / P4PORT / P4USER` 自动带入，路径前缀可读取 `p4 info` 的 client root；
  **`P4PASSWD` 从不读取、显示或保存**，由 `p4` 子进程继承环境。
