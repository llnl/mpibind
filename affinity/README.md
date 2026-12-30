
# Report the mapping of workers to the hardware

The `map` programs report the mapping of processes and threads to
CPUs, GPUs, NICs, and memory.

## Command-Line Options

```
Usage: map [-mem] [-pci] [-loc] [-proc] [-alloc] [-help]
```

* `-mem`: Allocate memory pages and report NUMA policy, backing NUMA node, and page size.
* `-pci`: Print PCIe bus addresses instead of logical OS device identifiers.
* `-loc`: Evaluate global NUMA, cache, device, and core utilization metrics across processes (or OpenMP thread in `map-omp`) and print a summary to `stderr`: 
   * **NUMA & L3**: Fraction of assigned logical CPUs sharing each worker's home NUMA and L3 cache domain.
   * **GPU & NIC**: Fraction of bound GPUs and active network interfaces sharing the worker's NUMA domain. 
   * **MEM** (when combined with `-mem`): Fraction of allocated pages placed on NUMA nodes local to the process's bound CPUs.
   * **Core utilization**: Fraction of physical cores across allocated nodes bound to compute threads (or all process threads when combined with `-proc`).
* `-proc`: When combined with `-loc`, include process-wide CPU bindings (`HWLOC_CPUBIND_PROCESS`) in `Core utilization` to detect unbound runtime or background helper threads (e.g., ROCm/HSA signal threads when `HSA_OVERRIDE_CPU_AFFINITY_DEBUG=0` is not set).
* `-alloc`: When combined with `-loc`, evaluate `Core utilization` against only the cores allowed in the job's cgroup/allocation (`hwloc_topology_get_allowed_cpuset`) rather than all physical cores on the node.


## Building

These programs are built with `makefile.mk`

``` bash
alias make='make -f makefile.mk'
```

| Configuration | Executable | Build Command |
| -- | -- | -- |
| MPI-only | map | `make` |
| MPI+OpenMP | map-omp | `WITH_OMP=1 make` |
| MPI+GPU | map-gpu | `WITH_NVIDIA_GPUS=1 make` or `WITH_AMD_GPUS=1 make` |
| MPI+OpenMP+GPU | map-omp-gpu | `WITH_OMP=1 WITH_NVIDIA_GPUS=1 make` |

If building with AMD GPU support, make sure ROCm is present in your
environment. Similarly, for NVIDIA GPU support, make sure CUDA is
present.


## Running

The programs can be run with any resource manager. The following
examples use Slurm and Flux.


```bash
$ srun -N1 -n4 ./map
  0 matrix32  56 CPUs: 0-27,112-139
  1 matrix32  56 CPUs: 28-55,140-167
  2 matrix32  56 CPUs: 56-83,168-195
  3 matrix32  56 CPUs: 84-111,196-223
```


```bash
$ srun -N1 -n4 ./map -mem
  0 matrix32  56 CPUs: 0-27,112-139
  0 matrix32     NUMA: 0 Default{} 4KB
  1 matrix32  56 CPUs: 28-55,140-167
  1 matrix32     NUMA: 2 Default{} 4KB
  2 matrix32  56 CPUs: 56-83,168-195
  2 matrix32     NUMA: 4 Default{} 4KB
  3 matrix32  56 CPUs: 84-111,196-223
  3 matrix32     NUMA: 7 Default{} 4KB
```

```bash
$ OMP_NUM_THREADS=3 srun -N1 -n4 ./map-omp
  0   0 matrix32   1 CPUs: 0
  0   1 matrix32   1 CPUs: 121
  0   2 matrix32   1 CPUs: 19
  1   0 matrix32   1 CPUs: 28
  1   1 matrix32   1 CPUs: 149
  1   2 matrix32   1 CPUs: 47
  2   0 matrix32   1 CPUs: 56
  2   1 matrix32   1 CPUs: 177
  2   2 matrix32   1 CPUs: 75
  3   0 matrix32   1 CPUs: 84
  3   1 matrix32   1 CPUs: 205
  3   2 matrix32   1 CPUs: 103
```

```bash
$ srun -N1 -n4 ./map-gpu
  0 matrix32   1 GPUs: 0000:5D:00.0
  0 matrix32  56 CPUs: 0-27,112-139
  1 matrix32   1 GPUs: 0000:4C:00.0
  1 matrix32  56 CPUs: 28-55,140-167
  2 matrix32   1 GPUs: 0000:DC:00.0
  2 matrix32  56 CPUs: 56-83,168-195
  3 matrix32   1 GPUs: 0000:CC:00.0
  3 matrix32  56 CPUs: 84-111,196-223
```

```bash
$ flux run -N1 -n4 -x ./map-gpu -loc -proc
# NUMA    locality: 100.0% (84/84)
# L3      locality:  33.3% (28/84)
# GPU     locality: 100.0% (4/4)
# Core utilization: 100.0% (96/96) [background threads unbound]
  0 tuolumne1031   1 GPUs: rsmi0
  0 tuolumne1031  21 CPUs: 1-7,9-15,17-23
  1 tuolumne1031   1 GPUs: rsmi1
  1 tuolumne1031  21 CPUs: 25-31,33-39,41-47
  2 tuolumne1031   1 GPUs: rsmi2
  2 tuolumne1031  21 CPUs: 49-55,57-63,65-71
  3 tuolumne1031   1 GPUs: rsmi3
  3 tuolumne1031  21 CPUs: 73-79,81-87,89-95
```

```bash
$ HSA_OVERRIDE_CPU_AFFINITY_DEBUG=0 flux run -N2 -n8 -x ./map-gpu -mem -loc -proc
# NUMA    locality: 100.0% (168/168)
# L3      locality:  33.3% (56/168)
# GPU     locality: 100.0% (8/8)
# NIC     locality: 100.0% (8/8)
# MEM     locality: 100.0% (16384/16384)
# Core utilization:  87.5% (168/192)
  0 tuolumne1020   1 GPUs: rsmi0
  0 tuolumne1020   1 NICs: cxi0
  0 tuolumne1020  21 CPUs: 1-7,9-15,17-23
  0 tuolumne1020     NUMA: 0 Default{} 4KB
  1 tuolumne1020   1 GPUs: rsmi1
  1 tuolumne1020   1 NICs: cxi1
  1 tuolumne1020  21 CPUs: 25-31,33-39,41-47
  1 tuolumne1020     NUMA: 1 Default{} 4KB
  2 tuolumne1020   1 GPUs: rsmi2
  2 tuolumne1020   1 NICs: cxi2
  2 tuolumne1020  21 CPUs: 49-55,57-63,65-71
  2 tuolumne1020     NUMA: 2 Default{} 4KB
  3 tuolumne1020   1 GPUs: rsmi3
  3 tuolumne1020   1 NICs: cxi3
  3 tuolumne1020  21 CPUs: 73-79,81-87,89-95
  3 tuolumne1020     NUMA: 3 Default{} 4KB
  4 tuolumne1031   1 GPUs: rsmi0
  4 tuolumne1031   1 NICs: cxi0
  4 tuolumne1031  21 CPUs: 1-7,9-15,17-23
  4 tuolumne1031     NUMA: 0 Default{} 4KB
  5 tuolumne1031   1 GPUs: rsmi1
  5 tuolumne1031   1 NICs: cxi1
  5 tuolumne1031  21 CPUs: 25-31,33-39,41-47
  5 tuolumne1031     NUMA: 1 Default{} 4KB
  6 tuolumne1031   1 GPUs: rsmi2
  6 tuolumne1031   1 NICs: cxi2
  6 tuolumne1031  21 CPUs: 49-55,57-63,65-71
  6 tuolumne1031     NUMA: 2 Default{} 4KB
  7 tuolumne1031   1 GPUs: rsmi3
  7 tuolumne1031   1 NICs: cxi3
  7 tuolumne1031  21 CPUs: 73-79,81-87,89-95
  7 tuolumne1031     NUMA: 3 Default{} 4KB
```

```bash
$ flux run -N1 -n4 -x ./map-gpu -loc 
# NUMA    locality: 100.0% (56/56)
# L3      locality:  50.0% (28/56)
# GPU     locality: 100.0% (8/8)
# Core utilization:  87.5% (56/64)
  0 frontier00088  14 CPUs: 1-7,9-15
  0 frontier00088   2 GPUs: rsmi4 rsmi5
  1 frontier00088  14 CPUs: 17-23,25-31
  1 frontier00088   2 GPUs: rsmi2 rsmi3
  2 frontier00088  14 CPUs: 33-39,41-47
  2 frontier00088   2 GPUs: rsmi6 rsmi7
  3 frontier00088  14 CPUs: 49-55,57-63
  3 frontier00088   2 GPUs: rsmi0 rsmi1
```

```bash
$ flux run -N1 -n4 -x ./map-gpu -loc -alloc
# NUMA    locality: 100.0% (56/56)
# L3      locality:  50.0% (28/56)
# GPU     locality: 100.0% (8/8)
# Core utilization: 100.0% (56/56)
  0 frontier00088  14 CPUs: 1-7,9-15
  0 frontier00088   2 GPUs: rsmi4 rsmi5
  1 frontier00088  14 CPUs: 17-23,25-31
  1 frontier00088   2 GPUs: rsmi2 rsmi3
  2 frontier00088  14 CPUs: 33-39,41-47
  2 frontier00088   2 GPUs: rsmi6 rsmi7
  3 frontier00088  14 CPUs: 49-55,57-63
  3 frontier00088   2 GPUs: rsmi0 rsmi1
```

