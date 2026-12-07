##############################################################
# Edgar A. Leon
# Lawrence Livermore National Laboratory
##############################################################

# To build with GPU support use the following:
# HAVE_NVIDIA_GPUS=1
# HAVE_AMD_GPUS=1


CFLAGS       = -Wall -Werror
LDFLAGS      = -lnuma
HIP_LDFLAGS  = -L$(shell hipconfig --path)/lib -lamdhip64 -lstdc++
MPI_INCDIR   = $(shell mpicc -show | sed -n 's/.*-I\([^ ]*\).*/\1/p' | head -1)
MPI_LIBDIR   = $(shell mpicc -show | sed -n 's/.*-L\([^ ]*\).*/\1/p' | head -1)
CUDA_LDFLAGS = -lcuda -L$(MPI_LIBDIR) -Xlinker -rpath -Xlinker $(MPI_LIBDIR) -lmpi

# Get hostname and strip trailing numbers
MACH        = $(shell hostname | sed 's/[0-9]*$$//')

# Program name
PROG_NAME   = map

OBJS        = cpu.o mem.o
ifneq ($(strip $(or $(HAVE_AMD_GPUS),$(HAVE_NVIDIA_GPUS))),)
GPU_FLAGS   = -DHAVE_GPUS
GPU_SUFFIX  = -gpu
OBJS       += gpu.o
endif


PROGS = $(PROG_NAME)$(GPU_SUFFIX)

all: $(PROGS)

mach: $(MACH)-$(PROG_NAME)$(GPU_SUFFIX)


$(PROG_NAME)$(GPU_SUFFIX) $(MACH)-$(PROG_NAME)$(GPU_SUFFIX): $(PROG_NAME).o $(OBJS)
ifneq ($(strip $(HAVE_AMD_GPUS)),)
	mpicc -fopenmp $^ -o $@ $(LDFLAGS) $(HIP_LDFLAGS)
else ifneq ($(strip $(HAVE_NVIDIA_GPUS)),)
	nvcc -ccbin gcc -Xcompiler -fopenmp $^ -o $@ $(LDFLAGS) $(CUDA_LDFLAGS)
else
	mpicc -fopenmp $^ -o $@ $(LDFLAGS)
endif

ifneq ($(strip $(HAVE_AMD_GPUS)),)
gpu.o: gpu.cpp affinity.h
	hipcc -c $<
else
gpu.o: gpu.cu affinity.h
	nvcc --Werror all-warnings -x cu -c $<
endif

$(PROG_NAME).o: $(PROG_NAME).c affinity.h
ifneq ($(strip $(HAVE_NVIDIA_GPUS)),)
	gcc $(CFLAGS) $(GPU_FLAGS) -fopenmp -I$(MPI_INCDIR) -c $<
else
	mpicc $(CFLAGS) $(GPU_FLAGS) -fopenmp -c $<
endif

cpu.o: cpu.c
	$(CC) $(CFLAGS) -c $<

mem.o: mem.c
	$(CC) $(CFLAGS) -c $<

gpu.cpp: gpu.cu
	hipify-perl $< > $@


clean:
	rm -f *.o *~ $(PROG_NAME) $(PROG_NAME)-gpu gpu.cpp
