Statky OS 系统壁纸
=================

默认浅色：light.rgb565 / light.jpg
默认深色：dark.rgb565 / dark.jpg

桌面进程 Desktop.stx 运行时从 /System/Wallpapers 读取 light.rgb565（浅色主题）
或 dark.rgb565（深色主题），不再把壁纸数据编译进程序。

.rgb565 为 480x300 像素、小端序 RGB565 原始位图（每像素 2 字节，共 288000 字节），
桌面会按当前分辨率进行双线性缩放显示。.jpg 是同图预览，可在文件管理器中查看。

如需更换壁纸，可替换对应 .rgb565 与 .jpg 文件并重新生成系统镜像。
