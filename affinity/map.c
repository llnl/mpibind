/***********************************************************
 * Edgar A. Leon
 * Lawrence Livermore National Laboratory
 ***********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mpi.h>
#include <omp.h>
#include <sys/mman.h>
#include "affinity.h"

static
void usage(char *name)
{
  printf("Usage: %s [-mem] [-omp] [-help]\n", name);
}

int main(int argc, char *argv[])
{
  /* Get rid of compiler warning */
  //  (void) verbose;

  /* Command-line options */
  int verbose = 0;
  int omp = 0;
  int mem = 0;
  int i;

  if (argc > 1)
    for (i = 1; i < argc; i++) {
      if ( strcmp(argv[i], "-v") >= 0 )
	verbose = 1;
      else if ( strcmp(argv[i], "-mem") == 0 )
	mem = 1;
      else if ( strcmp(argv[i], "-omp") == 0 )
	omp = 1;
      else if ( strcmp(argv[i], "-h") >= 0 ) {
	usage(argv[0]);
	return 0;
      }
    }
  //  printf("Args: mem=%d omp=%d verb=%d\n", mem, omp, verbose);

  int rank, np, size;
  char hostname[MPI_MAX_PROCESSOR_NAME];

  MPI_Init(&argc, &argv);
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &np);
  MPI_Get_processor_name(hostname, &size);

  char buf[LONG_STR_SIZE];
  int nc = 0;
  int ncpus = get_num_cpus();
#ifdef HAVE_GPUS
  int ngpus = get_gpu_count();
#endif

  // When calling 'map' with 'omp' sort with either command:
  // map -omp | sort -k1n -k2n
  // map -omp | sort -k1,1n -k2,2n
  if ( omp ) {
#ifdef HAVE_GPUS
#pragma omp parallel firstprivate(buf, nc) private(ncpus) shared(rank, np, ngpus)
#else
#pragma omp parallel firstprivate(buf, nc) private(ncpus) shared(rank, np)
#endif
    {
      int tid = omp_get_thread_num();
      ncpus = get_num_cpus();

      nc += sprintf(buf+nc, "%3d %3d %s %3d CPUs: ",
		    rank, tid, hostname, ncpus);
      nc += get_cpu_affinity(buf+nc);

#ifdef HAVE_GPUS
      nc += sprintf(buf+nc, "%3d %3d %s %3d GPUs: ",
		    rank, tid, hostname, ngpus);
      nc += get_gpu_affinity(buf+nc);
#endif

      /* Print per-worker information */
      printf("%s", buf);
    }
    /* Reset buffer after omp threads printed */
    nc = 0;
    buf[0] = '\0';
  } else {
    nc += sprintf(buf+nc, "%3d %s %3d CPUs: ",
		  rank, hostname, ncpus);
    nc += get_cpu_affinity(buf+nc);

#ifdef HAVE_GPUS
    nc += sprintf(buf+nc, "%3d %s %3d GPUs: ",
		  rank, hostname, ngpus);
    nc += get_gpu_affinity(buf+nc);
    //    if (verbose)
    //      nc += get_gpu_info_all(buf+nc);
#endif
  }

  if ( mem ) {
    size_t map_size;
    void *ptr = alloc_mem(4*2*MB, &map_size);

    if (ptr) {
      char mpol[LONG_STR_SIZE];
      get_mem_policy(mpol);

      size_t npages, psize;
      int numa = get_numa(getpid(), (uintptr_t)ptr, &npages, &psize);

      nc += sprintf(buf+nc, "%3d %s %3s NUMA: %d %s %zuKB\n",
		    rank, hostname, "", numa, mpol, psize);

      munmap(ptr, map_size);
    }
  }

  /* Print per-task information */
  printf("%s", buf);

  MPI_Finalize();

  return 0;
}
