# 票205交接：干净树终验、公开发布与清理

## 结论

票205完成，FINAL通过。冻结票200–205为**6/6 = 100%**，里程碑M0/M1/M2/FINAL为**4/4 = 100%**。没有剩余冻结票，不再新增范围。

## 源码与发布身份

- 集成主线最终源码提交：`119395fe3`（`fix(205): read source archive revisions in guest runner`）。隔离终验工作树对应提交`2698e696d`已cherry-pick回主线。
- 公开仓库：[https://github.com/xinzhuwang-wxz/ewokos-learn](https://github.com/xinzhuwang-wxz/ewokos-learn)，`PUBLIC`，默认分支`main`。
- 完整源码与干净克隆实测版本：`0bd1f2b62e69fb7573504a02e91ca1ae421976fd`。
- 发布整理提交：`66895b8`导入清理源码，`58a9401`重写构建验证README，`0bd1f2b6`把`hardwares/`、`projects/`补为普通目录。随后文档进一步改为以ewokos-learn自身改动与学习路径为主，并明确链接上游[MisaZhu/ewokos](https://github.com/MisaZhu/ewokos)。
- 发布不依赖子模块、内部worktree或额外源码包；不覆盖上游远端。

## 干净工作树冻结性能复核

| 维度 | 原A/基线 | 当前B | 结果与Guard |
|---|---:|---:|---|
| virtfs批量读取 | 7.691376 MiB/s | 14.604884 MiB/s | **+89.886%**，超过2.106618噪声带；逐块内容检查通过 |
| Qwen host CPU推理 | 0.147472 tok/s | 0.160300 tok/s | **+8.699%**；decode降低**8.002%**；输出IDs、load/prefill/RSS及恢复Guard通过 |
| macOS arm64 CPU图形 | 326.338 ms | 247.372 ms | 改善**78.966ms / 24.198%**；绝对、配对、方向、RSS及像素Guard通过 |

原A和上游公开数字直接复用，只测当前B及既有恢复入口，未放宽Guard或增加榜单。

其它复核：x86 `kernel.elf`为278488 bytes，nm不含`kmalloc_vm/kfree_vm`；AHCI/NVMe首次/再次启动、读写/sync、卸载重挂、removed-error、重插新mount、旧数据回读与恢复写入通过，HDD七项`PASS=7 FAIL=0`；SSH重启、HTTP 400后恢复、NFS缺失后恢复均通过。

## 最终完整干净克隆复验

在云端全新克隆`/root/autodl-tmp/ewokos-learn-complete-check`实际完成AArch64用户态、rootfs和内核构建，然后执行既有runner：

```sh
python3 tools/edge/run_edge202_guest.py \
  --source-dir /root/autodl-tmp/ewokos-learn-complete-check \
  --image /root/autodl-tmp/ewokos-learn-complete-check/porting.qemu/system/root_aarch64.img \
  --output-dir /root/autodl-tmp/ewokos-learn-complete-evidence
```

客体运行配方为`make -C porting.qemu/kernel run-headless`，TCG、cortex-a72、8192 MiB、snapshot、无host forwarding。结果`status=pass`、`ticket=202`、`source_revision=0bd1f2b6`、`qemu_exit_status=0`，最终输出`EDGE202_GUEST_PASS`。

- 合法输入`1,5,9`两次均精确输出`177 106 177`；首次`genids: rc=0`，错误后恢复也为`rc=0`。
- `1,bad,9`：`genids: rc=1 invalid input`。
- `1,256,9`：`genids: rc=1 token id 256 out of range`。
- `/etc/passwd`作为模型：`cannot parse GGUF`、`genids: rc=1 load failed`。

最终`guest/result.json`记录的身份与哈希：

| 项 | SHA-256 / 值 |
|---|---|
| source revision | `0bd1f2b6` |
| model | `f045492d71bbd13e3551773c39bac220dd49331761ca69f70f65c3071d16a861` |
| cubin | `5e3a6ec63f0ae98cc7a6b53bca4d022792b889f0090f5b99048c38804cba11c3` |
| root image | `61a40b940fa18ef4c6524f54944c9b454db8eff022bad6da5cd6155c989651e3` |
| kernel | `ac591e4c10a7e75fd2febd39a1cd1fb2a55c47780cbed0bcd1ca08d122115ed6` |
| fixed input | `9f8714fec1d269a964e579722215e423aaacdfb51e7ba9e82dddecd816a90665` |

该复验确认首次发布遗漏嵌套工作树内容的问题已经修复；最终克隆包含完整普通目录源码，而不是只有目录占位。

## 发布安全与文档

- 未上传真实Wi-Fi配置、SSH host key、固定私钥、用户凭据、云连接信息、内部票据或原始大型证据。
- WLAN只保留example配置，SSH host key首启生成或本地注入；许可与第三方来源说明保留。
- README以ewokos-learn自身的源码组织、具体改动、学习路径、复现命令、实测与边界为主；上游链接和原作者明确保留，不复制上游项目介绍。
- 按用户授权删除原始大型evidence后，本handoff与200–204 handoff保留关键命令、行为、数值和哈希；不声称原始证据目录仍存在。

## 本机与云端清理

本机删除：约26 GiB`.scratch`（其中evidence约18 GiB、evidence-retained约8.6 GiB）、4.3 GiB`ewokos-final-205`工作树，以及staging、clone-check、final-check、complete-check临时命名目录。唯一保留目录整理为`/Users/bamboo/Githubs/ewokos-learn`，与GitHub同步。磁盘可用空间从52 GiB增至96 GiB。

云端删除：本项目所有`ewokos*`、`e74*`、`e66*`源码/输出、模型副本、镜像、归档和工具。删除前无本项目QEMU、make或推理活动进程。系统盘占用由63%降至19%，数据盘由87%降至20%；未删除SSH配置或`/root/autodl-tmp`本身。

## 保留边界与用户事项

- 64/66/67扩展长尾和物理板专属测试为deferred，不冒充通过；无板卡不阻塞本轮目标。
- 上游CUDA/TensorRT及板卡数字只作带来源参照，未宣称本轮重测。
- 未执行云实例关机，未声称停止计费；用户在AutoDL控制台确认关机与存储费用即可，不阻塞源码交付。
