# Statky OS

Statky 使用自己的 x86-64 内核、exFAT 驱动、Prism 合成器和应用 ABI。系统卷挂载在 `/`，个人卷挂载在 `/home`。使用 `cd /home`、`ls`、`cat`、`ps` 和 `dialog Hello` 操作终端。

## 构建和启动

在项目目录使用 PowerShell、Node.js、Noto Sans SC 与包含 clang、ld.lld、llvm-objcopy 的 LLVM 工具链。构建脚本默认查找 Android NDK，也可以用 `-Bin` 指定工具目录。

```powershell
./build.ps1
./run.ps1
```

默认使用 BIOS、512 MiB 内存、IDE 系统盘、SVGA 显示和单核 x86-64。将 `build/Statky.img` 作为硬盘镜像启动。启动扇区加载内核，exFAT 分区从 LBA 1024 开始。默认使用系统盘快照，个人卷保存在 `Documents-exFAT.img`。先关闭虚拟机再替换硬盘文件。使用 `./tools/vmware.ps1 -Name Statky-Native` 可从本次构建导出独立的 VMware 系统盘与配置。不会覆盖旧虚拟机或附加个人卷。

首次启动单独创建 exFAT 个人卷，旧版 StatFS 的 `Documents.img` 保留在原处，不会自动转换。请使用同一版本的系统镜像与内核。当前驱动支持项目生成的 MBR 0x07 分区、每簇一个 512 字节扇区、连续文件和目录，最多 512 个缓存节点，分配位图最多覆盖 256 MiB 数据。目录空间预分配，用尽后创建返回失败。不能把任意外部 exFAT 盘当作已支持的可写盘。

## 原生模块

使用 `user/layout.ld` 和 `New-StatkyModule` 生成独立的原生二进制。应用使用 STX1（32 位比较模式）或 STX2（原生 x86-64 用户态）和 `app` 入口；Browser.stx（Browser 壳 + WebDeck 引擎）使用 STX2。驱动使用 SKD1、x86-64 System V ABI 和 `DriverEntry`。文件头是八个小端 32 位整数，依次为魔数、格式版本 1、装载基址、入口偏移、代码结束偏移、可写区偏移、文件长度和内存长度。代码从 4096 字节开始。可写区按页对齐，后续零初始化区仅占内存。内核检查模块类型、地址、入口和长度。只有旧版 Statky 客户端保留 PE 兼容加载，未实现 Win32 API。

参考 `user/hello.c` 和 `user/bench.c`。独立应用基址为 0x04000000，映像含静态数据不超过 2 MiB。调用 `create_window("My App",640,420,5)` 可声明窗口，绘制到 `PKGSURF` 后调用 `call(COMMIT,PKGSURF)`。通过 `dialog(title,text,kind)` 调用系统对话框。系统服务和应用共用 32 个槽，其中 17 个用于独立应用。内置系统服务按规范路径识别。无需固定到任务栏，直接在 Atlas 中打开或输入 `run bench`、`run /home/Test.stx`。

## Linux x86-64 兼容层

内核使用单独的 64 位用户代码段和 SYSCALL 入口运行 x86-64 ELF。当前 PT_LOAD 要求在 0x400000 到 0x1000000（固定地址 ELF）或重定位后的 0x40000000 到 0x42000000（PIE） 之间，最高地址不含，按页分隔且不能同时可写和可执行。运行外部文件可使用 `linux /home/tool.elf 参数` 或 `linux /home/tool 参数`。文件管理器识别 .elf。Linux 进程的文件视图只读，根目录对应 Statky 的 `/Linux`，没有个人卷读写权限。标准输入返回 EOF，标准输出和错误输出送到终端。未实现的系统调用返回 ENOSYS。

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

### Orbit 图形测试

运行 `linux orbit.elf`，或打开系统盘上的 `/Linux/bin/orbit.elf`。点击画布以鼠标位置为中心放大，右侧可以切换 Mandelbrot 和 Julia、配色、缩小和复位。窗口空闲时进程阻塞等待点击。

`linux/orbit.c` 使用 Linux x86-64 系统调用。每个进程的 `/dev/fb0` 对应自己的 800 × 464 XRGB8888 窗口，支持查询屏幕参数、定位和写入。通过 `/dev/input/event0` 读取本窗口的绝对坐标和左键点击。这里只实现了测试所需的 fbdev 和 evdev 子集，未提供 framebuffer mmap、X11 或 Wayland。可用 `node tools/launch-check.js --orbit` 在 QEMU 中检查绘图、交互和重新打开。

包含 arch、basename、cat、dirname、echo、false、grep、head、hostname、id、ls、nl、pwd、rev、seq、stat、true、uname、uptime、wc 的基础功能。参数支持限于源码中实现的子集。内核中的简化动态链接器能从 `/Linux/lib` 递归加载依赖（主程序和依赖合计最多 24 个对象）并解析部分 x86-64 重定位。`dynmain.elf` 验证共享库计算结果 49、文件私有映射和解除映射。ELF 映像与 brk 堆按段和页分配，共用上述地址范围，栈独立。运行 large.elf 会检查两层共享库、12 MiB BSS、6 MiB 堆收缩再分配、openat 和文件属性查询，成功输出 openat/stat OK。每个 Linux 进程另有 64 MiB 的私有映射地址区，使用 E820 标为可用的 256 到 512 MiB 物理内存，跳过 ISO 占用部分。建议分配至少 512 MiB 内存。支持 4 KiB 页、匿名或文件私有映射、按页 mprotect（无访问、只读、读写）和局部 munmap，映射会立即分配物理页，不支持共享映射、固定地址或可执行映射。

复杂程序常用的系统调用也已补齐：`clock_gettime`/`gettimeofday`/`time`/`clock_getres`、`nanosleep`/`clock_nanosleep`（可被时钟中断唤醒）、`getrandom`、`poll`/`ppoll`/`select`/`pselect6`（带超时与事件唤醒）、`pipe`/`pipe2`、`dup`/`dup2`/`dup3`、`fcntl`、`getcwd`/`chdir`/`fchdir`、`statx`/`statfs`/`fstatfs`、`prlimit64`/`getrlimit`、`sysinfo`、`sched_yield`/`sched_getaffinity`、`futex` 最小实现、`rt_sigaction`/`rt_sigprocmask` 等信号空操作，以及 `/dev/null`、`/dev/zero`、`/dev/urandom`（`/dev/random` 同源）和 `/proc/self/exe`、`/proc/self/cwd` 的 `readlink`。`mremap` 支持原地增长或移动扩展并保留数据，`madvise` 接受已映射范围。启动栈补齐 `AT_RANDOM`、`AT_PLATFORM`、`AT_HWCAP`、`AT_CLKTCK`、`AT_SECURE` 和 `AT_EXECFN`；写入操作仍返回只读文件系统错误。`/Linux/bin/complex.elf` 覆盖这些接口，运行 `linux complex.elf` 成功会输出 `Linux complex syscalls OK`。当前没有通用动态链接环境、完整 libc 支持、线程（clone）、进程派生、网络套接字或 Linux 图形栈，不能运行 Chrome。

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
