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

使用 `user/layout.ld` 和 `New-StatkyModule` 生成独立的原生二进制。应用使用 STX1、32 位 x86 和 `app` 入口。驱动使用 SKD1、x86-64 System V ABI 和 `DriverEntry`。文件头是八个小端 32 位整数，依次为魔数、格式版本 1、装载基址、入口偏移、代码结束偏移、可写区偏移、文件长度和内存长度。代码从 4096 字节开始。可写区按页对齐，后续零初始化区仅占内存。内核检查模块类型、地址、入口和长度。只有旧版 Statky 客户端保留 PE 兼容加载，未实现 Win32 API。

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

包含 arch、basename、cat、dirname、echo、false、grep、head、hostname、id、ls、nl、pwd、rev、seq、stat、true、uname、uptime、wc 的基础功能。参数支持限于源码中实现的子集。内核中的简化动态链接器能从 `/Linux/lib` 递归加载依赖（主程序和依赖合计最多 12 个对象）并解析部分 x86-64 重定位。`dynmain.elf` 验证共享库计算结果 49、文件私有映射和解除映射。ELF 映像与 brk 堆按段和页分配，共用上述地址范围，栈独立。运行 large.elf 会检查两层共享库、12 MiB BSS、6 MiB 堆收缩再分配、openat 和文件属性查询，成功输出 openat/stat OK。每个 Linux 进程另有 64 MiB 的私有映射地址区，使用 E820 标为可用的 256 到 512 MiB 物理内存，跳过 ISO 占用部分。建议分配至少 512 MiB 内存。支持 4 KiB 页、匿名或文件私有映射、按页 mprotect（无访问、只读、读写）和局部 munmap。映射会立即分配物理页，不支持共享映射、固定地址或可执行映射。运行测试应出现 `8 MiB VM OK`。当前没有通用动态链接环境、完整 libc 支持、线程、进程派生、网络套接字或 Linux 图形栈，不能运行 Chrome。

## 回归测试

```powershell
node tools/launch-check.js
node tools/launch-check.js --linux --all
python tools/exfat_validate.py build/Statky.img
node tools/launch-check.js --persist
```

测试使用系统盘快照和独立临时卷。第一项检查跨卷启动、并发实例、错误文件和槽位复用，第二项检查 20 个工具的退出结果，并运行独立测试卷上无扩展名的 ELF 探针，验证参数、TLS 和 SSE2。测试截屏保存在 build 目录中。

## 图形性能

运行 `./run.ps1` 启用可用的 VirGL 渲染设备，使用 `./run.ps1 -No3D` 可单独测试显示驱动。运行 `run bench` 并在活动监视器中打开「性能 → GPU」。型号来自渲染器能力查询或显示驱动，PCI 位置来自设备枚举。显示显存统计的是扫描输出缓冲区及显示适配器报告的容量。

内核每 100 个时钟节拍采样一次。3D 统计渲染提交耗时，Copy 统计图像读回和向显示缓冲区复制的耗时，利用率取两者较大值。读回可能包含等待渲染完成的时间。这些数据是 Statky 驱动路径的忙碌比例，不能直接等同于芯片硬件计数器。无需额外监控程序。

运行 `node tools/launch-check.js --gpu` 可在隔离测试盘上启动评测，验证三角形读回、3D 和 Copy 曲线以及显示显存图。

桌面窗口使用 CPU 合成。拖动和动画期间，Prism 复用下层窗口的合成结果。性能页单列桌面合成的 CPU 占用，Copy 包括显示写入，鼠标指针独立刷新不计入合成帧数。运行 `node tools/launch-check.js --drag --gpu` 检查拖动、最小化后的画面还原和 Copy 采样。省略 `--gpu` 可检查未启用 VirGL 的路径。

## VMware 测试版

构建后运行 `./tools/vmware.ps1 -Name Statky-Lab -Samples`，打开 `build/Statky-Lab/Statky-Lab.vmx`。新建的个人卷含 ClickLab.stx、probe.elf、statbox.elf 和 Readme.txt。运行 `node tools/launch-check.js --persist` 对两块盘的副本写入目录并冷启动，检查目录记录、活动监视器和三个样例。旧版已损坏的卷不会自动修复或覆盖。
