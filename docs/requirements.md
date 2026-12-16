# System requirements

What it takes to run Super Mario Galaxy 2 through Galaxy Recomp, from runs we measured. Only one machine has been
measured so far; reports from others are welcome.

## Summary

| | Minimum | Tested |
|---|---|---|
| OS | Windows 10/11 x64, or Linux x64 (preview, untested in game) | Windows 11 x64 |
| CPU | x86-64 with AVX2 (x86-64-v3) | Ryzen 7 5700X (8 cores / 16 threads) |
| RAM | 16 GB | 16 GB |
| GPU | Vulkan 1.3 | RTX 5060 Ti 8 GB |
| Disk | About 5 GB for an installed copy (2.7 GB measured), plus the dump while setup runs | NVMe SSD |

AMD and Intel GPUs are untested.

## Measured runs

Ryzen 7 5700X, RTX 5060 Ti 8 GB, 1920x1080, muted, a scripted run from a new file through the prologue into Sky
Station Galaxy (15/12, five runs, [galaxy-plan.md](galaxy-plan.md)):

| Scene | Mean fps per 60 s | 1% low | Worst frame | GPU busy | VRAM |
|---|---|---|---|---|---|
| Prologue and Sky Station Galaxy | 60.0 | 52 to 56 | under 100 ms | about 5 % | 2.9 of 8 GB |

The game is light on the GPU: its own Vulkan calls go to the driver unchanged. Weaker cards should hold 60 fps;
numbers are welcome in an issue with the CPU, GPU, RAM, scene and fps.
