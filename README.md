# Statky OS 0.4

在 Windows 项目目录双击 Start-Statky.cmd。默认使用项目内 qemu 目录中的支持 GTK 显示的标准 QEMU，亦可通过 run.ps1 -Qemu 指定完整路径。虚拟机配置为 64 MiB、单核 x86、BIOS、IDE、Standard VGA、vmport 绝对指针，无网络。请在关闭虚拟机后再重编译。

## 桌面

- Atlas.exe 是启动时显示的文件管理器。应用和驱动列表直接读取系统盘目录。点击可执行文件的“启动”即可运行独立程序，也可唤起内置应用。
- “此电脑”列出只读系统盘 C: 和个人盘 D:。两者均为 QEMU 虚拟盘，不访问宿主盘符。支持前进、后退、上一级、刷新、当前目录搜索、按名称排序和分页。
- D: 使用 Documents.img，最多 128 个文件和文件夹，目录最多 12 层。可新建、重命名、删除空目录、复制或剪切文档。新建文档时输入文件名，回车切换到正文，再点击保存。文件名限 23 个 ASCII 字符，正文限 240 个可打印 ASCII 字符。备份时先关机，再复制 Documents.img。
- Pulse.exe 提供性能、进程和系统信息。CPU 时间来自虚拟时钟采样。私有内存是映射容量，显示合成统计软件提交和像素传输。在进程页单击任意一行可结束对应进程，确认框显示具体进程名和影响。便笺和文件管理器还可暂停或恢复。点击已结束的应用对应的底部图标可重新启动。
- Memo.exe 为临时便笺，结束进程会丢失内容。长期保存文字请使用 Atlas。
- Dwm.exe 是系统渲染进程，唯一直接访问显示的任务：负责窗口合成、系统边框、叠放、圆角、动效、任务栏与输入分发。应用可用 STYLE 系统语请求 STYLE_BORDERLESS 改为无边框，默认由系统绘制边框。Tab 切换窗口，Esc 隐藏窗口。减号隐藏窗口。关闭独立程序或已安装应用的窗口会结束对应进程。
- Desktop.exe 是桌面外壳，仅绘制壁纸和任务栏到共享的 BACK 缓冲，不依赖它渲染任何窗口。

## 故障处理

进程页中 Dwm、Desktop 和 Beacon 是有独立地址空间的系统服务。内核空闲统计在下方显示。驱动在内核态执行，没有独立 PID。
结束 Dwm 时系统不会停机：内核与 Beacon 会立即把它拉回来，窗口位置、叠放与主题由内核保存的 WmState 恢复，最多只短暂缺少边框。结束 Desktop 只会丢失壁纸与任务栏，直到重新启动它。暂停不适用于监视器自身和系统服务。

Beacon 每 250 毫秒检查桌面和监视器心跳，以及有待处理输入的便笺和文件管理器。超过约 3.5 秒无响应或出现用户态异常时尝试重启进程，未保存内容可能丢失。连续恢复次数受限。内核异常、不可屏蔽中断、守护服务失效等会触发停机。显示初始化后可见蓝色诊断页，按 R 重启，串口日志在 build/statky-04.log。若时钟中断或整个虚拟机停止工作，软件监测无法保证生效。

## 构建与测试

使用 Windows PowerShell、Node.js 22.2+、Noto Sans SC 以及含 clang、ld.lld、llvm-objcopy 的 LLVM。build.ps1 默认识别本机 Android NDK，可用 -Bin 手动指定工具目录。可执行模块为 Statky 自有 ABI 的 PE32 文件，不能直接在 Windows 上运行。Canvas.sys 与 Pointer.sys 是固定地址的内核态模块。

```powershell
.\build.ps1 -RefreshFont
.\run.ps1 -Test
.\build.ps1 -TestHang
node tools/interaction.js --hang
node tools/preview.js desktop notes processes recovery stop
.\run.ps1
```

-TestHang 另行生成 build/hang-test.img，让监视器首次启动时故意卡住。交互测试会在 QEMU 内注入 NMI 并验证重启，检查五个进程的结束与重启、取消系统警告、桌面自动恢复、关闭守护后继续运行及桌面不可恢复时的停机行为。测试使用 build 下的测试盘，独立于 Documents.img。构建只替换系统镜像。系统启动扇区读取内核，内核从 LBA 1024 的目录加载应用和驱动。使用独立 CR3、用户态绘制和只读窗口缓冲区映射。系统仅针对 QEMU 验证，不适合物理机安装。

## 独立应用

文件管理器和终端先在 StatFS 中定位文件，再通过 `spawn_file(vol,inode)` 请求启动。只有系统卷上指定路径的内置应用会复用系统进程。独立应用无需注册文件关联、安装包或固定任务栏图标。终端可以执行 `run bench`、`run D:/Other/Test.exe`。单独的文件名先查当前目录，再查系统卷的 `/System/Apps`。

- 使用 Statky 用户态 ABI，参考 `user/bench.c` 和 `user/hello.c`。当前加载器要求无导入表的 x86 PE32，映像基址为 0x04000000，映像含静态数据最大 2 MiB。依赖 Windows API 的程序无法直接运行。
- 在首次提交前可调用 `create_window("My App",640,420,5)`。客户区宽度 180–844，高度 1–480，标题最多 39 字节。把像素绘制到 `PKGSURF` 并调用 `call(COMMIT,PKGSURF)`，Dwm 会在首次提交后显示窗口。省略窗口声明时使用文件名和 640×420 客户区。
- 每个实例有独立的输入队列、内存和窗口。当前 16 槽 ABI 留出两个独立应用槽，最小化仍会占用。可用 `EVENT`、`WAIT`、`QUERY`、`TIME`、`CLOCK`、`MSGBOX` 和 `EXIT`。普通应用没有任意文件读写权限。`TEMP_CREATE` 允许在个人卷根目录创建一个由系统命名的临时文件，仅限本实例读写和删除，退出时清理。
- 构建后运行 `node tools/launch-check.js`，在 QEMU 中用系统镜像快照和单独的测试盘检查跨卷启动、多实例、加载失败及位置复用。
