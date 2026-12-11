
# Report the mapping of workers to the hardware

The `map` programs report the mapping of processes and threads to
CPUs, GPUs, and memory.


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
examples use Slurm.

To report the memory mapping, use the `-mem` runtime option.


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
