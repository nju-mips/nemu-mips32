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
`NEMU-MIPS32 features`，勾选 `Use the x86-64 JIT instead of the interpreter`，
保存后重新运行 `make`。使用 MMU 缓存、译码缓存、指令或 ELF 性能统计、函数跟踪时该选项不可用。

编译时只选择一个 CPU 执行引擎。启用 JIT 后，`make run-xxx` 直接运行翻译代码。
初始化失败或执行到未支持的指令时，模拟器报错并以非零状态退出。
要使用解释器，请关闭 `CONFIG_JIT` 后重新编译。

JIT 可翻译 KSEG0 和 KSEG1 中的 DDR 和 BRAM 代码。写入已翻译的代码会使缓存失效。
开启中断、执行非空延迟槽或通过 TLB 取指时，JIT 使用单指令翻译块。
GDB、差分测试和逐条日志同样使用单指令翻译块。

### 基本块优化

启用 JIT 时，`CONFIG_JIT_OPT` 默认开启。可以在 `make menuconfig` 中切换
`Optimize JIT basic blocks`，保存后运行 `make -j8`。关闭此开关仍然使用 JIT。

- `src/cpu/jit/ir/` 将基本块译成中间表示，保留每条客户指令的原始编码和位置。
- `src/cpu/jit/opt/` 做常量传播、常量折叠、代数化简、死写删除和指令融合。
  例如，比较结果写入通用寄存器后，紧随其后的条件分支可以直接使用主机标志位。
- 除了跨块保留的固定寄存器，分配器还可以为块内常用的一个通用寄存器分配
  临时主机寄存器。访存离开快速路径时，先写回该访存之前的寄存器状态。
- 对延迟槽为空的前向条件分支，连续翻译顺序执行路径。跳转时只记录实际执行的
  前缀。单步翻译不合并基本块。被消除的写入仍计入客户指令数和 CP0 Count。
- 对短循环，`opt/loop.c` 从回边反向检查基址和步长能否保持字对齐。
  入口检查通过后可以复用对齐信息，未通过时仍执行逐次检查的 JIT 代码。
  宿主支持 BMI2 时，可变移位可以直接使用 SHLX、SHRX、SARX。
- x86 后端将直接入口按缓存行对齐，尽量避免条件跳转跨越 32 字节边界。
  比较与分支融合时，可以在两条路径分别写回已知的布尔结果。
- 批量执行时，`window.c` 预留约 4 GiB 的宿主虚拟地址空间，将 KSEG0 中的 DDR
  映射到相同的共享内存。只有已翻译代码页的 JIT 视图被设为只读。
  越界访问和写代码页会产生宿主 SIGSEGV，处理函数核对地址和访存指令位置后，
  转入对应指令的慢路径。单步执行或关闭优化时用显式检查。

`tests/jit-opt.sh` 在独立目录编译另一种优化配置和解释器，检查三者在寄存器
重叠、访存慢路径、比较与分支、延迟槽和 Count 等用例上的结果。成功后可以用
以下命令让两个 JIT 版本运行同一个 REF 镜像。

```sh
tests/jit-opt.sh
make clean-microbench
make compile-microbench INPUT=REF
for opt in off on; do
  build/nemu-opt-$opt -b -e ../nexus-am/apps/microbench/build/microbench-mips32-npc.elf
done
```

### 浮点执行

两个引擎都使用小端 MIPS32 的 FR=0 寄存器布局。双精度数的低字放在偶数寄存器，
高字放在相邻的奇数寄存器。支持 S、D 标量运算、W 和 L 转换、16 种比较条件、
条件移动、BC1 分支及其 likely 形式、浮点访存和标量 COP1X 乘加。
不支持 FR=1、成对单精度 PS 和 NaN2008。

JIT 直接生成 MFC1、MTC1、MFHC1、MTHC1 和 MOV.S/D 的 x86-64 搬运指令，
执行时检查 Status.CU1。其他浮点操作在翻译时绑定对应的 C 函数。解释器在执行时
选择操作。两条路径共用 SoftFloat 和 FCSR 的舍入、异常及写回规则。

### 运行和验证

将 [mipstest](https://github.com/nju-mips/mipstest) 和
[nexus-am](https://github.com/nju-mips/nexus-am) 放在本仓库的同级目录。
准备好 `mips-linux-gnu-` 交叉工具链和 SDL 1.2 开发库后，在仓库根目录执行以下命令。
`interrupt_jit_defconfig` 显式启用 JIT、中断和图形设备，会覆盖当前 `.config`。

```sh
make interrupt_jit_defconfig
make -j8
make run-insttest
make run-intrtest
make run-extest
make run-tlbtest
make run-fputest
make run-cputests
make run-microbench INPUT=REF
```

每个用例都应打印 `HIT GOOD TRAP`。遇到 `BAD TRAP` 时进程也可能返回零。
切换 MicroBench 输入规模前先执行 `make clean-microbench`，避免复用旧镜像。

可选的 `NEMU_JIT_LOG=1` 输出翻译块地址和代码大小，`NEMU_JIT_STATS=1` 输出执行统计。
两者只控制日志。

| 字段 | 含义 |
| --- | --- |
| `native` | 生成的 x86-64 代码执行的客户指令数，包含合并执行的空延迟槽 |
| `helpers` | 翻译块调用 C 辅助函数的次数，包括浮点操作、CP0、TLB、异常和访存慢路径 |
| `fetch_faults` | 取指阶段触发的异常次数，此时尚未执行客户指令 |

`tests/jit-suite.sh` 运行上述测试，并在独立目录编译一份关闭 JIT 的对照程序。
前六组对比末尾指令和寄存器。fputest 还逐条比对 PC 和通用寄存器日志。
REF 检查输入规模和全部 10 项校验。
日志保存在 `build/jit-suite/`。其中的 `tests/jit.sh` 可单独运行，覆盖分支延迟槽、
代码写入及其非缓存地址别名、CP0 Count 回绕和定时器中断挂起，并检查执行未支持的
BEQL 指令时 JIT 是否报错退出。
