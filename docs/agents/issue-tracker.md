# 本地票据

唯一票源为 .scratch/<feature>/spec.md 与 issues/NN-slug.md。上游 MisaZhu/ewokos 作为源码来源。跨功能依赖写完整相对路径。同组依赖用编号。票据和状态随 Git 提交，评论追加在票尾。负责人先查重、读历史及 .out-of-scope/ 的既有决定，验证需求与公共入口，再给出类别、状态、验收和边界。
认领条件为 ready-for-agent、open、无 owner 且所有前驱均已 done。验证失败重开或建修复票并挂回集成/终验票。后拆的票及时补入对应关口的 Blocked by，检查环路。完成实现票不自动关闭父 spec。完成时填验收命令、实际输出位置、提交和 owner；最终由负责人按全部条件收口。
