# MemSweep

简体中文 | [English](README.en.md)

轻量的 Windows 内存清理工具：打开窗口，点一下“立即清理”就行，没有任何设置。

![MemSweep 界面](docs/screenshot.png)

## 特点

- **简单**：只有一个按钮，用“内存充足”“占用偏高”这样的一句话说明当前状态
- **轻巧**：单个 exe，不到 1 MB，无需安装，不依赖第三方库
- **干净**：不联网、不开机自启、不写注册表设置，关闭窗口就退出
- **透明**：代码不多，每一步做了什么都写在下面的[原理](#原理)里
- **命令行版**：可以单独执行某个步骤，并查看每一步的结果

## 下载

到 [Releases](https://github.com/yyddy6/MemSweep/releases/latest) 下载 `MemSweep.exe`，双击即可运行。需要命令行版的话，再下载 `memsweep-cli.exe`。

## 系统要求

- 64 位 Windows 10（1703 及以上）或 Windows 11
- 管理员权限（清理内存的系统接口需要）

> 目前只在 Windows 11 上测试过。

## 使用

### 图形界面

运行 `MemSweep.exe`，同意管理员授权，点“立即清理”。

圆环在占用达到 80% 时变橙色，达到 90% 时变红色。如果“本次释放”变成红色的“部分未完成”，说明有步骤没有成功，可以用命令行版查看是哪一步。

### 命令行

清理需要在管理员终端中运行：

```bat
memsweep-cli status                            查看内存占用
memsweep-cli list                              列出全部清理步骤
memsweep-cli clean                             执行默认步骤
memsweep-cli clean working-sets,standby-low    只执行指定步骤
```

退出码：`0` 成功，`1` 有步骤失败，`2` 参数错误。

## 编译

需要 64 位 [MinGW-w64](https://www.mingw-w64.org/)（GCC，支持 C++17），并把它的 `bin` 目录加入 `PATH`，然后在项目目录运行：

```bat
.\build.bat
```

生成的 `MemSweep.exe` 和 `memsweep-cli.exe` 在 `build\` 目录。重新编译前请先关闭正在运行的 MemSweep。

程序图标已包含在仓库里，需要修改时编辑并运行 `python tools\make_icon.py`。界面大小由 `src/main.cpp` 开头的 `kZoom` 控制。

## 原理

程序先启用 `SeProfileSingleProcessPrivilege` 和 `SeIncreaseQuotaPrivilege` 两个特权，然后按顺序执行下列步骤。图形界面只执行默认为“开”的步骤。

| 步骤 | 命令行名称 | 默认 | 作用 | 实现 |
|---|---|:---:|---|---|
| 清空进程工作集 | `working-sets` | 开 | 把各程序的内存页移出物理内存，占用下降主要靠这步 | `NtSetSystemInformation(0x50)`，命令 2 |
| 收缩系统文件缓存 | `file-cache` | 开 | 释放系统缓存的文件数据 | `NtSetSystemInformation(0x51)` |
| 刷新磁盘写入缓冲 | `flush-volumes` | 开 | 把还没写完的数据写入硬盘 | `FlushFileBuffers`，逐个本地固定磁盘 |
| 写出已修改页 | `modified-pages` | 关 | 把改动过的内存页写入硬盘，较慢 | `NtSetSystemInformation(0x50)`，命令 3 |
| 清空全部备用列表 | `standby` | 关 | 丢弃全部备用缓存，比较激进 | `NtSetSystemInformation(0x50)`，命令 4 |
| 清除低优先级备用列表 | `standby-low` | 开 | 只丢弃不太重要的缓存 | `NtSetSystemInformation(0x50)`，命令 5 |
| 整理注册表缓存 | `registry-cache` | 开 | 回收注册表占用的内存 | `NtSetSystemInformation(0x9B)` |
| 合并相同内存页 | `combine-pages` | 开 | 内容相同的内存页只保留一份 | `NtSetSystemInformation(0x82)` |

## 局限

- 清理不会减少程序真正需要的内存。被移出的页再次使用时要重新调入，所以清理后可能短暂卡顿，占用也会逐渐回升。
- 内存泄漏或物理内存不足，需要关闭占用高的程序或加装内存来解决。
- 上述 `NtSetSystemInformation` 用法属于未公开接口，未来的 Windows 版本可能改变其行为。

## 常见问题

**为什么需要管理员权限？**
清空其他进程的工作集、收缩系统缓存都需要系统特权，普通权限下这些步骤会失败。

**会丢失数据吗？**
程序不会结束进程，也不会修改或删除你的文件。

**需要经常清理吗？**
不需要。Windows 会自己管理内存，建议只在内存紧张、准备打开大型程序之前使用。

**为什么 Windows 提示“未知发布者”？**
程序没有数字签名。如果不放心，可以查看源码后自行编译。

## 目录结构

```
src/cleaner.*   清理核心，图形版和命令行版共用
src/main.cpp    图形界面
src/cli.cpp     命令行版
res/            图标、清单、版本信息
tools/          图标生成脚本
docs/           文档图片
```

## 参与贡献

欢迎提交 Issue 和 Pull Request。反馈问题时请附上 Windows 版本，以及在管理员终端中运行 `memsweep-cli clean` 的输出。

## 许可证

[MIT](LICENSE)
