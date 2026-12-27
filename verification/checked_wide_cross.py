"""Cross-compile the fixed-width kernel and execute a bounded oracle corpus."""
from pathlib import Path
import subprocess
import sys
import tempfile

from elftools.elf.elffile import ELFFile
import unicorn as u
from unicorn import arm_const as arm, arm64_const as aa, x86_const as x86, riscv_const as rv
from checked_wide import generate, ROOT

def emulate(binary, target):
    arch, mode, sp, lr, ret, pc = {
        **{f"riscv{bits}": (u.UC_ARCH_RISCV, flag, rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_RA,
                            rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_PC)
           for bits, flag in [(32, u.UC_MODE_RISCV32), (64, u.UC_MODE_RISCV64)]},
        "thumb": (u.UC_ARCH_ARM, u.UC_MODE_THUMB | u.UC_MODE_MCLASS,
                  arm.UC_ARM_REG_SP, arm.UC_ARM_REG_LR, arm.UC_ARM_REG_R0, arm.UC_ARM_REG_PC),
        "aarch64": (u.UC_ARCH_ARM64, 0, aa.UC_ARM64_REG_SP, aa.UC_ARM64_REG_LR,
                    aa.UC_ARM64_REG_X0, aa.UC_ARM64_REG_PC),
        "x86": (u.UC_ARCH_X86, u.UC_MODE_32, x86.UC_X86_REG_ESP, None,
                x86.UC_X86_REG_EAX, x86.UC_X86_REG_EIP),
    }[target]
    cpu = u.Uc(arch, mode)
    stop = 0xf00000
    cpu.mem_map(0x10000, 0xff0000)
    with binary.open("rb") as file:
        elf = ELFFile(file)
        for seg in elf.iter_segments():
            if seg["p_type"] == "PT_LOAD":
                cpu.mem_write(seg["p_vaddr"], seg.data())
        if lr is None:
            cpu.mem_write(stop - 4, stop.to_bytes(4, "little"))
            cpu.reg_write(sp, stop - 4)
        else:
            cpu.reg_write(sp, stop)
            cpu.reg_write(lr, stop | int(target == "thumb"))
        cpu.emu_start(elf.header.e_entry, stop, count=100000000)
    if cpu.reg_read(pc) != stop or cpu.reg_read(ret):
        raise RuntimeError((target, cpu.reg_read(pc), cpu.reg_read(ret)))


def main(tmp):
    count = generate(tmp, 16)
    for triple in ('thumb-freestanding-eabi', 'aarch64-freestanding-none',
                   'riscv32-freestanding-none', 'riscv64-freestanding-none',
                   'x86-freestanding-none', 'wasm32-freestanding'):
        arch = triple.split('-')[0]
        wasm = arch == 'wasm32'
        flags = (['-Wl,--no-entry', '-Wl,--export=run'] if wasm else
                 ['-Wl,-e,run', '-Wl,--image-base=0x10000'])
        if arch == 'thumb':
            flags.append('-mcpu=cortex_m4')
        binary = tmp / (arch + ('.wasm' if wasm else '.elf'))
        subprocess.run([sys.executable, '-m', 'ziglang', 'cc', '-target', triple,
                        '-ffreestanding', '-nostdlib', '-O2', '-fno-stack-protector',
                        *flags, '-I', tmp, '-I', ROOT/'include',
                        ROOT/'verification/checked_wide.c', '-o', binary], check=True)
        if wasm:
            subprocess.run(['node', '-e', """
                const mod = new WebAssembly.Module(require('fs').readFileSync(process.argv[1]));
                const result = new WebAssembly.Instance(mod).exports.run();
                if (result !== 0) throw Error('Failure ' + result);
            """, binary], check=True)
        else:
            emulate(binary, arch)
        print(triple, count, 'passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as directory:
        main(Path(directory))
