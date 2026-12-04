# CW32L010 Workspace

基于 **CW32L010 (ARM Cortex-M0+, 48MHz, 64KB Flash, 4KB SRAM)** 的双工程工作区，支持 **本地 Keil MDK 调试** 与 **GitHub Actions (GCC) 云端自动编译**。

## 目录结构

- `projects/projection/` — 1.77" TFT (GC9106/GC9109NA) 12×12mm 1px 笔画投影工程
- `projects/gc6133_cam/` — GC6133 QVGA CMOS 摄像头驱动工程（QFN20, 2.8V 直连）
- `common/gcc/` — CW32L010 GCC 启动文件与链接脚本（`startup_cw32l010_gcc.s`、`cw32l010.ld`）
- `common/CMSIS/` — GCC 编译所需 CMSIS Core 头文件
- `docs/gc6133/` — GC6133 数据手册、FPC 线路图及原厂初始化参考代码

## 云端编译 (CI)

每次推送到 `main` / `master` 或提交 PR 时，GitHub Actions 会自动使用 `arm-none-eabi-gcc` 编译全部工程并上传 `.hex` / `.bin` 固件产物（Artifacts）。
