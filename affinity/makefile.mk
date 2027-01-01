##############################################################
# Edgar A. Leon
# Lawrence Livermore National Laboratory
##############################################################

# To build with GPU support use the following:
# WITH_NVIDIA_GPUS=1
# WITH_AMD_GPUS=1
# To build with OpenMP support use the following:
# WITH_OMP=1

##############################################################
# IMPORTANT: GNU OpenMP (libgomp) CPU Affinity Issue
##############################################################
# This issue ONLY affects builds with WITH_OMP=1 (OpenMP enabled).
# MPI-only and GPU-only builds work correctly with both GCC and
# Intel compilers.
#
# When compiling WITH_OMP=1 using 'gcc -fopenmp', the executable
# links with libgomp (GNU OpenMP runtime), which aggressively sets
# CPU affinity to 1 CPU per process during initialization - BEFORE
# main() even starts. This overrides any affinity set by job
# schedulers (mpibind, SLURM, etc.).
#
# SYMPTOM: Processes report only 1 CPU instead of the full
# allocation (e.g., 1 CPU instead of 28).
#
# SOLUTION: Use Intel compiler (mpicc wrapping icc) which links
# with libiomp5 (Intel OpenMP runtime). libiomp5 does NOT
# aggressively override CPU affinity.
#
# WORKAROUNDS if using GCC-based MPI with WITH_OMP=1:
# 1. Don't use WITH_OMP=1 (compile without OpenMP support)
# 2. Set environment variable: OMP_PROC_BIND=false
# 3. Set environment variable: GOMP_CPU_AFFINITY=""
# 4. Use LD_PRELOAD to load libiomp5 before libgomp
##############################################################

# HSA_OVERRIDE_CPU_AFFINITY_DEBUG=0 flux run -N2 -n8 -x mpibind/affinity/map-gpu -pci | sort

MPICC ?= mpicc

ifneq ($(MAKECMDGOALS),clean)
  # Detect if MPI bundles hwloc v1 symbols (T hwloc_bitmap_and)
  # or links libhwloc.so.5
  MPI_LIB_DIR := $(shell $(MPICC) -show 2>/dev/null | \
    grep -oE '/[^ ]+/lib(64)?' | head -n1)
  MPI_USES_HWLOC_V1 := $(shell \
    (nm -D "$(MPI_LIB_DIR)/libmpi.so" 2>/dev/null | \
    grep -q ' T hwloc_bitmap_and' || \
    ldd "$(MPI_LIB_DIR)/libmpi.so" 2>/dev/null | \
    grep -q 'libhwloc\.so\.5') && echo 1)

  ifeq ($(MPI_USES_HWLOC_V1),1)
    OPENMPI_MPICC := $(shell bash -lc 'module load openmpi >/dev/null 2>&1 && command -v $(notdir $(MPICC))' 2>/dev/null)
    ifneq ($(OPENMPI_MPICC),)
      ifeq ($(MAKELEVEL),0)
        $(warning MPI with hwloc v1 detected; building with $(OPENMPI_MPICC). Make sure to run 'module load openmpi' in your shell before running)
      endif
      MPICC := $(OPENMPI_MPICC)
    else
      $(error MPI with hwloc v1 detected (incompatible with hwloc v2). Please switch to a compatible MPI module (e.g., Open MPI or MPICH) before building)
    endif
  endif
endif

CFLAGS       = -Wall -Werror # -g -O0
LDFLAGS      = -lnuma $(HWLOC_LIBS)
HIP_LDFLAGS  = -L$(shell hipconfig --path)/lib -lamdhip64 -lstdc++
CUDA_LIBDIR  = $(shell dirname $$(which nvcc))/../lib64
CUDA_LDFLAGS = -L$(CUDA_LIBDIR) -Wl,-rpath,$(CUDA_LIBDIR) -lcudart -lcuda

HWLOC_CFLAGS := $(shell pkg-config --cflags hwloc 2>/dev/null)
HWLOC_LIBS   := $(shell pkg-config --libs hwloc 2>/dev/null)
# Fallback if pkg-config doesn't find hwloc
# (e.g., if HWLOC_ROOT is set by a module)
ifeq ($(HWLOC_LIBS),)
  ifdef HWLOC_ROOT
    HWLOC_CFLAGS := -I$(HWLOC_ROOT)/include
    HWLOC_LIBS   := -L$(HWLOC_ROOT)/lib -Wl,-rpath,$(HWLOC_ROOT)/lib -lhwloc
  else
    HWLOC_LIBS   := -lhwloc
  endif
endif

# Get hostname and strip trailing numbers
MACH        = $(shell hostname | sed 's/[0-9]*$$//')

# Program name
PROG_NAME   = map

OBJS        = cpu.o mem.o nic.o loc.o

# Add OpenMP flags if requested
ifneq ($(strip $(WITH_OMP)),)
OMP_FLAGS   = -DWITH_OMP -fopenmp
OMP_SUFFIX  = -omp
else
OMP_FLAGS   =
OMP_SUFFIX  =
endif

# Add GPU support if requested
ifneq ($(strip $(or $(WITH_AMD_GPUS),$(WITH_NVIDIA_GPUS))),)
GPU_FLAGS   = -DHAVE_GPUS
GPU_SUFFIX  = -gpu
OBJS       += gpu.o
endif


PROGS = $(PROG_NAME)$(OMP_SUFFIX)$(GPU_SUFFIX)

all:
	$(MAKE) -f $(firstword $(MAKEFILE_LIST)) clean
	$(MAKE) -f $(firstword $(MAKEFILE_LIST)) $(PROGS)

mach:
	$(MAKE) -f $(firstword $(MAKEFILE_LIST)) clean
	$(MAKE) -f $(firstword $(MAKEFILE_LIST)) $(MACH)-$(PROG_NAME)$(OMP_SUFFIX)$(GPU_SUFFIX)

.PHONY: all mach clean


# Link with mpicc (Intel compiler) to use libiomp5 instead of libgomp.
# For NVIDIA GPU builds, we use mpicc instead of nvcc to avoid libgomp.
# This requires manually linking CUDA runtime libraries (-lcudart -lcuda).
$(PROG_NAME)$(OMP_SUFFIX)$(GPU_SUFFIX) $(MACH)-$(PROG_NAME)$(OMP_SUFFIX)$(GPU_SUFFIX): $(PROG_NAME).o $(OBJS)
ifneq ($(strip $(WITH_AMD_GPUS)),)
	$(MPICC) $(OMP_FLAGS) $^ -o $@ $(LDFLAGS) $(HIP_LDFLAGS)
else ifneq ($(strip $(WITH_NVIDIA_GPUS)),)
	$(MPICC) $(OMP_FLAGS) $^ -o $@ $(LDFLAGS) $(CUDA_LDFLAGS)
else
	$(MPICC) $(OMP_FLAGS) $^ -o $@ $(LDFLAGS)
endif

ifneq ($(strip $(WITH_AMD_GPUS)),)
gpu.o: gpu.cpp affinity.h
	hipcc $(HWLOC_CFLAGS) -c $<
else
gpu.o: gpu.cu affinity.h
	nvcc --Werror all-warnings -x cu $(HWLOC_CFLAGS) -c $<
endif

# Compile map.c with mpicc (Intel compiler) to avoid libgomp affinity issues
$(PROG_NAME).o: $(PROG_NAME).c affinity.h
	$(MPICC) $(CFLAGS) $(GPU_FLAGS) $(OMP_FLAGS) -c $<

cpu.o: cpu.c
	$(CC) $(CFLAGS) -c $<

mem.o: mem.c
	$(CC) $(CFLAGS) -c $<

nic.o: nic.c
	$(CC) $(CFLAGS) $(HWLOC_CFLAGS) -c $<

loc.o: loc.c
	$(MPICC) $(CFLAGS) $(HWLOC_CFLAGS) -c $<

gpu.cpp: gpu.cu
	hipify-perl $< > $@


clean:
	rm -f *.o *~ $(PROG_NAME) $(PROG_NAME)-omp $(PROG_NAME)-gpu $(PROG_NAME)-omp-gpu gpu.cpp
