
### Report the mapping of workers to the hardware

The `map` and `map-gpu` programs report the mapping of processes and
threads to CPUs, GPUs, and memory. The `map` program reports the
CPU mappings, while `map-gpu` reports both the CPU and GPU mappings.

The programs' options include:
* `-omp` Report the mapping of OpenMP threads
* `-mem` Report the memory mapping

#### Running

The programs can be run with any resource manager. The following
examples use Flux.


```bash
$ flux run -N1 -n4 -x ./map
  0 tioga19  16 CPUs: 0-15
  1 tioga19  16 CPUs: 16-31
  2 tioga19  16 CPUs: 32-47
  3 tioga19  16 CPUs: 48-63
```

```bash
$ flux run -N1 -n4 -x ./map -mem
  0 tioga19  16 CPUs: 0-15
  0 tioga19     NUMA: 0 Default{} 4KB
  1 tioga19  16 CPUs: 16-31
  1 tioga19     NUMA: 1 Default{} 4KB
  2 tioga19  16 CPUs: 32-47
  2 tioga19     NUMA: 2 Default{} 4KB
  3 tioga19  16 CPUs: 48-63
  3 tioga19     NUMA: 3 Default{} 4KB
```

```bash
$ OMP_NUM_THREADS=5 flux run -N1 -n4 -x ./map -omp
  0   0 tioga19   1 CPUs: 0
  0   1 tioga19   1 CPUs: 4
  0   2 tioga19   1 CPUs: 7
  0   3 tioga19   1 CPUs: 10
  0   4 tioga19   1 CPUs: 13
  1   0 tioga19   1 CPUs: 16
  1   1 tioga19   1 CPUs: 20
  1   2 tioga19   1 CPUs: 23
  1   3 tioga19   1 CPUs: 26
  1   4 tioga19   1 CPUs: 29
  2   0 tioga19   1 CPUs: 32
  2   1 tioga19   1 CPUs: 36
  2   2 tioga19   1 CPUs: 39
  2   3 tioga19   1 CPUs: 42
  2   4 tioga19   1 CPUs: 45
  3   0 tioga19   1 CPUs: 48
  3   1 tioga19   1 CPUs: 52
  3   2 tioga19   1 CPUs: 55
  3   3 tioga19   1 CPUs: 58
  3   4 tioga19   1 CPUs: 61
```

```bash
$ flux run -N1 -n8 -x ./map-gpu
  0 tioga19   1 GPUs: 0000:d1:00.0
  0 tioga19   8 CPUs: 0-7
  1 tioga19   1 GPUs: 0000:d6:00.0
  1 tioga19   8 CPUs: 8-15
  2 tioga19   1 GPUs: 0000:c9:00.0
  2 tioga19   8 CPUs: 16-23
  3 tioga19   1 GPUs: 0000:ce:00.0
  3 tioga19   8 CPUs: 24-31
  4 tioga19   1 GPUs: 0000:d9:00.0
  4 tioga19   8 CPUs: 32-39
  5 tioga19   1 GPUs: 0000:de:00.0
  5 tioga19   8 CPUs: 40-47
  6 tioga19   1 GPUs: 0000:c1:00.0
  6 tioga19   8 CPUs: 48-55
  7 tioga19   1 GPUs: 0000:c6:00.0
  7 tioga19   8 CPUs: 56-63
```


#### Building

These programs are built with `makefile.mk`. By default `make`
builds the `map` program. To build `map-gpu` set an environment
variable as follows.

```bash
# Build with CPU support
$ make -f makefile.mk

# Build with support for AMD GPUs
# Make sure ROCm is present
$ HAVE_AMD_GPUS=1 make -f makefile.mk

# Build with support for NVIDIA GPUs
# Make sure CUDA is present
$ HAVE_NVIDIA_GPUS=1 make -f makefile.mk
```
