# Statky OS

## 软件商店与 Debian 软件源

双击 `Start-Statky.cmd` 或运行 `.\run.ps1`，启动器会自动连接商店组件，从开始菜单打开「软件商店」，或在终端输入 `store`。修改过内核或应用后先运行 `.\build.ps1 -ChromeRuntime` 更新镜像。

- 「发现」内置 84 个目录条目，按社交、办公、影音、设计、开发、工具、浏览和游戏分类。打开页面不请求网络。可按名称、包名或部分拼音别名搜索，例如 `weixin`、`huohu`、`jisuanqi`。未命中时用英文关键词查询 Debian；已有结果时也可以点击「搜索 Debian 全库」。仓库查询使用 https://deb.debian.org/debian/ Bookworm main amd64 索引，返回前 40 个匹配包，使用 Python 3.10+ 默认 HTTPS 代理。
- 目录包含已验证、可试装、未适配和仅下载四种状态。目录条目不保证软件当前仍在仓库或兼容本系统。微信、QQ、VS Code 和 Google Chrome 使用独立厂商下载地址，只提供 .deb 下载，依赖启动器网络和个人盘剩余空间。厂商渠道检查 HTTPS 来源和包容器格式，不提供 Debian 索引校验。下载前会根据个人盘的可用空间检查包大小。
- 「下载 .deb」将完整包分块写入 Statky 个人盘的 `/home/Downloads/包名.deb`，先写临时文件，通过传输校验后再改名。不覆盖同名文件。下载大小受个人盘剩余空间和 128 MiB 上限限制。列表仅展示部分 amd64 包，包名最多 22 字符，过滤部分库、开发和调试包。下载成功不代表系统能运行它。
- 在文件管理器打开个人盘的 Downloads 文件夹，双击 .deb 或选择「安装」，查看包名、大小和安装位置后确认。也可以在下载结束后直接确认安装。本地安装通过启动器在内存中解压已有包，无需主机保存副本。支持 data.tar.xz 和 data.tar.gz，解压上限 32 MiB，文件名应为 `包名.deb` 或 `包名_版本_架构.deb`。
- 「安装」支持 amd64 ELF 主程序。自动按 DT_NEEDED 和 Debian 的 Depends、Pre-Depends 查找缺少的动态库，核对包摘要并按 SONAME 递归收集。优先选择同名程序，也能识别包中唯一的可执行程序。共享库随应用封装到个人盘同一 ELF 文件末尾，卸载同步清理。需带 glibc 的系统镜像。已安装的旧应用需卸载重装才能补库。
- 离线安装 .deb 时，如果包内和基础运行库未提供所需的库，安装器会尝试联网补齐。当前不执行安装脚本，不管理桌面资源、插件、服务或 Debian 包的版本约束。每个包的数据解压上限 32 MiB，私有库上限 96 个，共计 64 MiB。实际可用空间受个人盘限制。
- 搜索 `qq`、`linuxqq` 或 `qqnt` 可找到腾讯 Linux QQ。通过腾讯官方网站解析 amd64 包链接，包大小上限 512 MiB，标准小容量个人盘可能不满足要求。此项目只提供下载入口，尚未实现 QQ 运行所需的完整环境。
- 「本地软件」自动读取系统镜像内置目录，带 glibc 的镜像包含 GNU Hello。普通启动安装到个人盘 `/home/StoreApps`，后续启动保留。可选的 `-Store` 使用独立的 `build/StoreHome.img` 和可选扩展盘 `build/StoreSource.img`。Chrome 预览模式的盘仍按快照运行。卸载保留下载的 .deb。

启动器通过本机回环连接 QEMU COM2。主机检查 HTTPS 证书、InRelease 中的索引 SHA-256、索引中的包长度和 SHA-256。传输包和 ELF 时另校验 CRC32。目前没有验证 InRelease 的 OpenPGP 签名。只运行自己信任的程序。

### Linux 应用信息和图标

商店保留离线推荐目录和搜索别名。联网时，桥接服务在后台读取 Debian DEP-11 的名称、摘要和 PNG 图标，按软件包名关联。部分厂商包通过对应的 Flathub 应用 ID 查询图标，下载地址仍使用原厂来源。首次加载可能较慢，索引缓存位于 `build/store-art-v1`。桥接端需要 Pillow 和 PyYAML（`python -m pip install Pillow PyYAML`）。缺少元数据或图标时保留通用符号。

下载的 .deb 原样保存在 /home/Downloads，配套显示信息另存于 /home/StoreInfo。安装时优先读取包内 .desktop 和匹配的 PNG，把显示信息附在 ELF 的私有依赖表后。旧版安装的应用可重新安装补齐信息。X11 程序提交的 _NET_WM_ICON、_NET_WM_NAME 或 WM_NAME 可覆盖启动时的图标和标题。普通裸 ELF 不保证有图标，当前不解析 SVG 或 XPM。

`node tools/launch-check.js --store-base-check` 用隔离测试源和测试图标验证搜索、下载、文件管理器、离线安装和启动。测试素材仅用于验证传输，不作为线上软件图标。

`python tools/store-bridge.py --check` 联网读取官方索引并检查 GNU Hello 包。`node tools/launch-check.js --store-check` 使用隔离测试盘和本地测试仓库，验证个人盘下载内容、重启后从文件管理器离线安装、再次重启后运行以及卸载。后者不验证外网。`node tools/launch-check.js --store-deps-check` 使用普通版镜像和本地测试源中的 XPaint、5 个独立共享库包，安装后断开源重启并验证 X11 绘制。

Statky 使用自己的 x86-64 内核、exFAT 驱动、Prism 合成器和应用 ABI。系统卷挂载在 `/`，个人卷挂载在 `/home`。使用 `cd /home`、`ls`、`cat`、`ps` 和 `dialog Hello` 操作终端。

## 构建和启动

在项目目录使用 PowerShell、Node.js、Noto Sans SC 与包含 clang、ld.lld、llvm-objcopy 的 LLVM 工具链。构建脚本默认查找 Android NDK，也可以用 `-Bin` 指定工具目录。

```powershell
./build.ps1
./run.ps1
```

默认使用 BIOS、512 MiB 内存、IDE 系统盘、SVGA 显示和 8 核 x86-64（TCG 多线程 + 512 MB 翻译缓存）。将 `build/Statky.img` 作为硬盘镜像启动。启动扇区加载内核，exFAT 分区从 LBA 1024 开始。默认使用系统盘快照，个人卷保存在 `Documents-exFAT.img`。先关闭虚拟机再替换硬盘文件。使用 `./tools/vmware.ps1 -Name Statky-Native` 可从本次构建导出独立的 VMware 系统盘与配置。不会覆盖旧虚拟机或附加个人卷。

首次启动单独创建 exFAT 个人卷，旧版 StatFS 的 `Documents.img` 保留在原处，不会自动转换。请使用同一版本的系统镜像与内核。当前驱动支持项目生成的 MBR 0x07 分区、每簇一个 512 字节扇区、连续文件和目录，最多 512 个缓存节点，分配位图最多覆盖 352 MiB 数据。目录空间预分配，用尽后创建返回失败。不能把任意外部 exFAT 盘当作已支持的可写盘。

## 原生模块

使用 `user/layout.ld` 和 `New-StatkyModule` 生成独立的原生二进制。应用使用 STX1（32 位比较模式）或 STX2（原生 x86-64 用户态）和 `app` 入口；Browser.stx（Browser 壳 + WebDeck 引擎）使用 STX2。驱动使用 SKD1、x86-64 System V ABI 和 `DriverEntry`。文件头是八个小端 32 位整数，依次为魔数、格式版本 1、装载基址、入口偏移、代码结束偏移、可写区偏移、文件长度和内存长度。代码从 4096 字节开始。可写区按页对齐，后续零初始化区仅占内存。内核检查模块类型、地址、入口和长度。只有旧版 Statky 客户端保留 PE 兼容加载，未实现 Win32 API。

参考 `user/hello.c` 和 `user/bench.c`。独立应用基址为 0x04000000，映像含静态数据不超过 2 MiB。调用 `create_window("My App",640,420,5)` 可声明窗口，绘制到 `PKGSURF` 后调用 `call(COMMIT,PKGSURF)`。通过 `dialog(title,text,kind)` 调用系统对话框。系统服务和应用共用 32 个槽，其中 17 个用于独立应用。内置系统服务按规范路径识别。无需固定到任务栏，直接在 Atlas 中打开或输入 `run bench`、`run /home/Test.stx`。

## Linux x86-64 兼容层

内核使用单独的 64 位用户代码段和 SYSCALL 入口运行 x86-64 ELF。当前 PT_LOAD 要求在 0x400000 到 0x1000000（固定地址 ELF）或重定位后的 0x40000000 到 0x42000000（小型 PIE）或 0x60000000（大型 PIE） 之间，最高地址不含，按页分隔且不能同时可写和可执行。运行外部文件可使用 `linux /home/tool.elf 参数` 或 `linux /home/tool 参数`。文件管理器识别 .elf。Linux 进程的文件视图只读，根目录对应 Statky 的 `/Linux`，没有个人卷读写权限。标准输入返回 EOF，标准输出和错误输出送到终端。未实现的系统调用返回 ENOSYS。

`linux/tools.c` 是本项目编写的多命令工具，使用独立的 Linux 启动代码和系统调用编号，不引用 Statky 头文件。构建为单个 `/Linux/bin/statbox.elf`，输入 `linux` 列出命令。也可以在 Linux 下用 `cc -nostdlib -static -no-pie -ffreestanding -fno-stack-protector -Os linux/start.S linux/tools.c -o statbox` 构建。

```
linux uname -a
linux ls /
linux cat /welcome.txt
linux wc /welcome.txt
linux grep Linux /welcome.txt
linux dynmain.elf
linux large.elf
```

### 大型 ELF 与外部解释器

超过 32 MiB 地址范围的 PIE 可占用一个 512 MiB 映像区，包含堆和解释器，同时只允许一个大型进程。缺页时从 exFAT 读取 4 KiB 页面，未初始化部分补零。可用物理页仍受内存池限制，没有换页文件。小型程序仍用独立页表。

- `linux sparse.elf` 在 300 MiB 未初始化数据区每隔 1 MiB 读写一次，不需要驻留全部页面。
- `linux handoff.elf` 通过 PT_INTERP 指定测试解释器 `/lib/ld-probe.so`。该程序检查 AT_BASE 后跳转至 AT_ENTRY，不执行通用动态链接。
- 将官方 Linux amd64 安装包中的 `opt/google/chrome/chrome` 提取为 `build/ChromeStable/chrome`，在构建后执行 `node tools/launch-check.js --chrome-probe`。测试会重建临时盘 `build/launch-scratch.img`，运行以上检查，再尝试加载 Chrome。当前预期停在缺少 `/Linux/lib64/ld-linux-x86-64.so.2`，测试通过不代表 Chrome 已启动。

### 可选 Debian glibc 测试镜像

将 Debian amd64 的 [libc6](https://security.debian.org/debian-security/pool/updates/main/g/glibc/libc6_2.36-9+deb12u15_amd64.deb) 和 [GNU Hello](https://deb.debian.org/debian/pool/main/h/hello/hello_2.10-3_amd64.deb) 放在下载目录。导入脚本验证指定版本的 SHA-256，仅提取所需文件，不执行安装脚本。默认构建不包含这些第三方文件。

```powershell
python tools/import-glibc.py
./build.ps1 -Glibc
node tools/launch-check.js --glibc
```

自动测试需要前述 Chrome 主程序。若已有 `build/ChromeStable/Chrome.img`，测试以快照方式使用，手动测试可运行 `./run.ps1 -ChromeTest -No3D`。在 Statky 终端输入 `linux hello.elf`、`linux hello.elf --version` 和 `linux /home/chrome`。此模式使用支持 RDRAND 的 QEMU CPU，个人盘不连接。只验证 GNU Hello 正常退出及 Chrome 动态链接器的交接，不保证 Chrome 可运行。

### Chrome 运行库测试

在上面 Debian glibc 导入步骤完成后，将官方 Linux x86-64 Chrome 主程序放在 `build/ChromeStable/chrome`。构建使用独立的 160 MiB 系统盘 `build/Statky-Chrome.img`。普通构建保留原路径 `build/Statky.img`。测试不写个人盘。

```powershell
python tools/import-chrome-libs.py --download
./build.ps1 -ChromeRuntime
node tools/launch-check.js --chrome-version
./run.ps1 -ChromeTest -No3D
```

导入工具读取 `tools/debian-libs.json`，验证软件包 SHA-256，递归解析 ELF 的 DT_NEEDED 和 SONAME，只选取需要的库。已下载的软件包默认从 Downloads 读取，也可以指定目录。离线导入可省略 `--download`。本地测试镜像仅用于兼容性开发。

手动启动需要已有的 `build/ChromeStable/Chrome.img`，第二块盘根目录存放原版 `chrome`。在终端使用 `linux /home/chrome --version`。该命令只测试启动和版本输出，不能验证桌面、网络、浏览器沙箱或多进程。系统没有完整的 Chrome 资源目录和 Linux 显示服务。

内核支持共享地址空间的 Linux 线程、私有 futex 等待及唤醒。运行 `node tools/launch-check.js --chrome-runtime --linux` 可检查线程、描述符、临时文件和稀疏映射。用户信号处理函数、跨进程共享内存仍不完整。

### Orbit 图形测试

运行 `linux orbit.elf`，或打开系统盘上的 `/Linux/bin/orbit.elf`。点击画布以鼠标位置为中心放大，右侧可以切换 Mandelbrot 和 Julia、配色、缩小和复位。窗口空闲时进程阻塞等待点击。

`linux/orbit.c` 使用 Linux x86-64 系统调用。每个进程的 `/dev/fb0` 对应自己的 800 × 464 XRGB8888 窗口，支持查询屏幕参数、定位和写入。通过 `/dev/input/event0` 读取本窗口的绝对坐标和左键点击。这里只实现了测试所需的 fbdev 和 evdev 子集，未提供 framebuffer mmap、X11 或 Wayland。可用 `node tools/launch-check.js --orbit` 在 QEMU 中检查绘图、交互和重新打开。

包含 arch、basename、cat、dirname、echo、false、grep、head、hostname、id、ls、nl、pwd、rev、seq、stat、true、uname、uptime、wc 的基础功能。参数支持限于源码中实现的子集。内核中的简化动态链接器能从 `/Linux/lib` 递归加载依赖（主程序和依赖合计最多 64 个对象）并解析部分 x86-64 重定位。`dynmain.elf` 验证共享库计算结果 49、文件私有映射和解除映射。ELF 映像与 brk 堆按段和页分配，共用上述地址范围，栈独立。运行 large.elf 会检查两层共享库、12 MiB BSS、6 MiB 堆收缩再分配、openat 和文件属性查询，成功输出 openat/stat OK。每个 Linux 进程另有 64 MiB 的私有映射地址区，使用 E820 标为可用的 256 到 512 MiB 物理内存，跳过 ISO 占用部分。建议分配至少 512 MiB 内存。支持 4 KiB 页、匿名或文件私有映射、按页 mprotect（无访问、只读、读写）和局部 munmap。映射会立即分配物理页，不支持共享映射、固定地址或可执行映射。运行测试应出现 `8 MiB VM OK`。当前没有通用动态链接环境、完整 libc 支持、线程、进程派生、网络套接字或 Linux 图形栈，不能运行 Chrome。

## Windows 兼容层（PE32）

内核加载器能识别带导入表的 32 位 i386 PE32 可执行文件（控制台或 GUI 子系统），将其重定位到 0x04000000 并应用 HIGHLOW 基址重定位。导入目录中的每个函数都被改写到内核在映像末尾生成的调用桩，桩通过 `int 0x30` 的 `WIN32CALL` 进入内核 WinAPI 分发表；未知导入会被替换为返回 0 的存根并保持正确的 stdcall 栈清理。每个进程有独立的 32 位堆（`HeapAlloc`/`VirtualAlloc`/`malloc` 等共享）、最小 TEB/PEB（`FS:[0]` SEH 链、`FS:[0x18]` 自指针、`FS:[0x30]` PEB、`FS:[0x2c]` TLS 数组）以及命令行与 argv/environ 数据块。

已实现的核心 API 包括：`GetStdHandle`、`WriteFile`/`WriteConsoleA/W`、`ReadFile`、`ExitProcess`、`GetCommandLineA`、`GetModuleHandleA`、`GetModuleFileNameA`、`GetVersion`、`GetSystemTime`/`GetTickCount`/`QueryPerformanceCounter`、`Sleep`、`VirtualAlloc`/`VirtualProtect`/`VirtualQuery`、堆与本地/全局内存、`MultiByteToWideChar`/`WideCharToMultiByte`、字符串函数、`Interlocked*`、`Tls*`、`MessageBoxA/W`（异步转成系统对话框）、大量 user32/gdi32/advapi32/ole32 存根，以及 MinGW-w64 UCRT 启动所需的 `__acrt_iob_func`、`__stdio_common_vfprintf`、`malloc/free`、`memcpy/strlen`、`_initterm`、`_configure_narrow_argv`、`exit` 等。控制台输出与 Linux ELF 共用终端的控制台管道。

在终端执行 `run hello.exe` 或在文件管理器中双击 `.exe` 即可启动。`build/win-hello.exe` 是构建脚本生成的最小自测 PE（导入 `GetStdHandle`、`WriteFile`、`ExitProcess`），`node tools/launch-check.js --win` 会验证它；若本机工具链带有 `i686-w64-mingw32-clang`，将 `win/hello-crt.c` 编译为 `build/win-crt.exe` 后同一测试还会运行真实 MinGW UCRT `printf` 程序。当前限制：仅支持 PE32（不支持 PE32+ / x64）、未实现窗口绘制与消息循环（GUI 相关 API 多为存根）、文件 API 未接入 Statky 卷（CreateFile 等返回失败），无线程创建。

## 回归测试

```powershell
node tools/launch-check.js
node tools/launch-check.js --linux --all
node tools/launch-check.js --win
node tools/launch-check.js --motion
node tools/launch-check.js --drag
python tools/exfat_validate.py build/Statky.img
node tools/launch-check.js --persist
```

测试使用系统盘快照和独立临时卷。第一项检查跨卷启动、并发实例、错误文件和槽位复用，第二项检查 20 个工具的退出结果，并运行独立测试卷上无扩展名的 ELF 探针，验证参数、TLS 和 SSE2。测试截屏保存在 build 目录中。

## 图形性能

运行 `./run.ps1` 启用可用的 VirGL 渲染设备，使用 `./run.ps1 -No3D` 可单独测试显示驱动。运行 `run bench` 并在活动监视器中打开「性能 → GPU」。型号来自渲染器能力查询或显示驱动，PCI 位置来自设备枚举。显示显存统计的是扫描输出缓冲区及显示适配器报告的容量。

内核每 100 个时钟节拍采样一次。3D 统计渲染提交耗时，Copy 统计图像读回和向显示缓冲区复制的耗时，利用率取两者较大值。读回可能包含等待渲染完成的时间。这些数据是 Statky 驱动路径的忙碌比例，不能直接等同于芯片硬件计数器。无需额外监控程序。

运行 `node tools/launch-check.js --gpu` 可在隔离测试盘上启动评测，验证三角形读回、3D 和 Copy 曲线以及显示显存图。

桌面窗口使用 CPU 合成。拖动和动画期间，Prism 复用下层窗口的合成结果。性能页单列桌面合成的 CPU 占用，Copy 包括显示写入，鼠标指针独立刷新不计入合成帧数。运行 `node tools/launch-check.js --drag --gpu` 检查拖动、最小化后的画面还原和 Copy 采样。省略 `--gpu` 可检查未启用 VirGL 的路径。

## 桌面交互与动画

Prism 合成器新增：双击窗口标题栏最大化/还原（带缓动缩放过渡，内容按比例放大，再次双击恢复原位置）、`Alt+Tab` / `Alt+Shift+Tab` 循环切换可见窗口并显示带淡入淡出的切换浮层、`Alt+F4` 关闭当前窗口、`Win+D` 最小化/恢复全部窗口、`Win+L` 锁屏。控制中心、开始菜单、任务栏右键菜单、网络浮层都有弹出过渡；通知会以右下角 Toast 滑入并在约 2 秒后自动淡出；锁屏有暗化淡入。弹层复用窗口帧缓存后会主动失效 `frameOwner`，避免弹出层关闭后窗口内容残留。

## VMware 测试版

构建后运行 `./tools/vmware.ps1 -Name Statky-Lab -Samples`，打开 `build/Statky-Lab/Statky-Lab.vmx`。新建的个人卷含 ClickLab.stx、probe.elf、statbox.elf 和 Readme.txt。运行 `node tools/launch-check.js --persist` 对两块盘的副本写入目录并冷启动，检查目录记录、活动监视器和三个样例。旧版已损坏的卷不会自动修复或覆盖。

### Linux X11 窗口测试

`STATKY_CHROME_DIR` 指定存放 `chrome`、`Chrome.img` 和 `rt` 的目录。未设置时优先使用 `D:/Statky-build-archive` 中的对应文件，缺失时使用 `build/ChromeStable`。Chrome 测试盘以快照方式挂载。编译产物仍在项目的 `build` 下。

准备好 glibc 和 Debian 依赖后执行以下命令。

```powershell
./build.ps1 -ChromeRuntime
node tools/launch-check.js --x11
```

手动测试时运行 `./run.ps1 -ChromeTest -No3D`，在 Statky 终端输入 `linux xpaint.elf`，单击画面可切换日夜。应用链接 Debian 的 libxcb，使用 DISPLAY=:0 和本地 Unix 套接字。自动测试会检查白天的水面、倒影和单击后的月亮像素。

每个 Linux 进程最多可建立 8 条 X11 连接，共享窗口编号和一个可见的 800×480 TrueColor 绘制区域。每条连接独立保存未收齐的请求和回复。支持窗口映射通知、重绘、图像裁剪和鼠标点击。键盘输入、完整窗口管理和多数 X11 扩展仍待实现。测试程序 xpaint 使用 800×464 窗口，只有收到 MapNotify 和 Expose 才会开始绘制。

### Linux Chrome 离线首帧测试

在已有 Chrome.img 和 rt 的环境中，把可使用的 TrueType 字体放入 `build/ChromeStable/fonts`，或将 `STATKY_LINUX_FONT` 指向本地 TTF。构建优先读取项目下的 glibc 和 chrome-libs，缺失时查找 D 盘归档的 build-live。系统镜像写入 `build/Statky-Chrome.img`，Chrome 数据盘保留在原处。

```powershell
./build.ps1 -ChromeRuntime
node tools/launch-check.js --chrome-offline
```

该测试只用于查看 Chrome 首次启动界面。QEMU 关闭网络，两块磁盘都使用快照。Chrome 以单进程模式运行，关闭浏览器沙箱、Crashpad 和 GPU 加速。不要在这个模式下访问外部内容。测试不会点击同意按钮。检查 `build/ChromeOffline.png` 和 `build/launch.log`，确认正文和按钮都可见。收到最后一行像素只说明有绘图请求。常规 `--chrome-gui` 测试保留 Chrome 默认沙箱。

`node tools/launch-check.js --chrome-preview` 会打开可交互的 QEMU 窗口，使用 RTL8139 和用户模式 NAT。启动时等待自动输入完成。脚本在 Statky 终端运行 `dns example.com`，每 15 秒更新启动阶段、DNS 和 NTP 状态。关闭 QEMU 即丢弃本次会话。`--chrome-network-check` 可在无界面模式验证同一流程。两种模式均使用快照，Chrome 使用单进程诊断配置并关闭沙箱。Linux 兼容层目前仅提供本地套接字，Statky DNS 成功不代表 Chrome 能打开网页。

### Linux 子进程与窗口联调

在 ChromeRuntime 镜像的终端执行 `linux sparse.elf gui`。父进程调用 fork，子进程执行 `/bin/xpaint.elf`。点击画面切换日夜，关闭窗口后父进程用 wait4 读取状态。自动测试使用 `node tools/launch-check.js --fork-gui`。使用 `node tools/launch-check.js --chrome-runtime --linux` 检查普通 fork、glibc 风格的 clone、execve 失败后再次执行、父子内存隔离和退出状态。

- fork 复制已驻留的私有页，未触碰的稀疏区域仍按需分配。当前未使用写时复制。一个大 ELF 映像族最多同时占用三套大页表，还受空闲页和任务槽约束。
- 进程型 clone 仅接受 SIGCHLD 和可选的 CHILD_SETTID、CHILD_CLEARTID。用户命名空间尚未实现。打开 X11 连接后及从非主线程发起的进程复制暂不支持。
- execve 使用空闲任务槽装载替换映像，保留 PID。只接受 Linux 挂载树内的绝对路径，参数和环境合计最多 64 项、900 字节。暂不支持多线程及已连接 X11 的进程执行替换。
- wait4 支持指定子进程或任意子进程、阻塞等待与 WNOHANG。尚无完整的资源用量统计、信号投递、共享文件偏移及 Unix 套接字跨进程语义。
