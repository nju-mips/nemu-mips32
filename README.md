# MIPS32-NEMU

与noop同步的模拟器

## 内存映射

MIPS32-NPC中的内存映射定义如下（来自nexus-am/am/arch/mips32-npc/README.md）：
```
0xbfc00000 - 0xbfcfffff: BRAM
0x80000000 - 0x8fffffff: DDR (cached)
0xa0000000 - 0xafffffff: DDR (uncached)
0xb0000000 - 0xb0000fff: GPIO-trap
0xbfe94000 - 0xbfe94fff: Keyboard
0xbff00000 - 0xbff0ffff: Mac (almost completed)
0xbfe95000 - 0xbfe95fff: PerfCounter
0xb0002000 - 0xb0002fff: RTC
0xb0003000 - 0xb0003fff: screen config
0xbfe50000 - 0xbfe50fff: uartlite serial
0xbfe80000 - 0xbfe80fff: spi flash
0xb0400000 - 0xb04fffff: video memory
```

## 编译与运行

* 配置nemu-mips32
  * `make menuconfig`, 手动配置
  * `make xx_defconfig`, 使用缺省配置
* 编译
  * `make`
* 运行elf文件
  * `build/nemu -b -e xx.elf`
* 运行binary文件
  * `build/nemu -b -i xx.elf`
* 调试elf文件，请先安装gdb-multiarch
  * `build/nemu -e xx.elf`

## linux

* how to run linux on nemu-mips32 ?
  * `git clone https://github.com/nju-mips/minilab -b run-linux`
  * `cd minilab && git clone https://github.com/nju-mips/nemu-mips32 nemu -b M2`
  * `cd M2 && make run`

## configs

* `make microbench_defconfig`,专门为microbench优化的配置，暂时不可用
* `make mips32r1_defconfig`，运行linux/debian所用的配置，没有窗口，跑不了microbench
* `make noop_defconfig`,用于和noop/woop差分测试的配置，可以运行microbench

## linux configs
* `ARCH=mips make noop_debian_defconfig`，运行debian的，有完整的网络栈，镜像比较大
* `ARCH=mips make noop_defconfig`，用来在noop/woop上差分测试的镜像
* `ARCH=mips make noop_emu_defconfig`，同上，不过大小非常小，用来快速验证
* `ARCH=mips make noop_spi_defconfig`，启用了spi，可以从spi flash启动busybox/systemd
* `ARCH=mips make noop_legacy_boot_defconfig`，可以在命令行指定initrd的地址，进而启动1号进程

## 可选的 x86-64 JIT

`CONFIG_JIT` 默认关闭。在 Linux x86-64 上运行 `make menuconfig`，进入
`NEMU-MIPS32 features`，勾选 `Enable x86-64 JIT for batch execution`，保存后重新运行 `make`。
使用 MMU 缓存、译码缓存、指令或 ELF 性能统计、函数跟踪时该选项不可用。

JIT 在批处理模式下翻译 KSEG0 DDR 中的常用整数指令。设备访问、非对齐访存、
非空延迟槽分支和未支持的指令交给解释器。写入已翻译的代码会清空缓存。
当客户程序设置 Status.IE 时，模拟器切回解释器。单步、GDB、差分测试和逐指令日志也使用解释器。

开启 JIT 后，可以用同一个 ELF 对比两条执行路径。设置 `NEMU_JIT_LOG=1` 可查看每次翻译的地址范围和生成的代码大小。

```sh
NEMU_JIT_LOG=1 build/nemu -b -e image.elf
NEMU_INTERPRET=1 build/nemu -b -e image.elf
```

### 回归测试

将 [mipstest](https://github.com/nju-mips/mipstest) 和
[nexus-am](https://github.com/nju-mips/nexus-am) 放在本仓库的同级目录。
准备好 `mips-linux-gnu-` 交叉工具链和 SDL 1.2 开发库后，在仓库根目录执行以下命令。
`interrupt_jit_defconfig` 显式启用 JIT、中断和图形设备，会覆盖当前 `.config`。

```sh
make interrupt_jit_defconfig
make -j8
tests/jit.sh
make run-insttest
make run-intrtest
make run-extest
make run-tlbtest
make run-cputests
make run-microbench INPUT=REF
```

`tests/jit.sh` 检查是否实际生成了翻译块，并对比两条执行路径的寄存器和末尾指令记录。
用例覆盖分支延迟槽、代码写入及其非缓存地址别名、CP0 Count 回绕和定时器中断挂起。

每个用例都应打印 `HIT GOOD TRAP`。遇到 `BAD TRAP` 时进程也可能返回零。
切换 MicroBench 输入规模前先执行 `make clean-microbench`，避免复用旧镜像。
