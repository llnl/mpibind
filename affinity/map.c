/***********************************************************
 * Edgar A. Leon
 * Lawrence Livermore National Laboratory
 ***********************************************************/

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <mpi.h>
#ifdef WITH_OMP
#include <omp.h>
#endif
#include <sys/mman.h>
#include "affinity.h"

#define USAGE_STR "Usage: %s [-mem] [-pci] [-loc] [-help]\n"
#define MAX_DEVS 32

/*
 * When calling 'map-omp' sort with either command:
 * map-omp | sort -k1n -k2n
 * map-omp | sort -k1,1n -k2,2n
 */

/*
 * Prints clean integer or single-decimal percentages
 */
static
void print_locality_line(const char *label, long loc, long tot)
{
  if (tot <= 0)
    return;

  /* For output to work well with 'sort -n' either:
     Print to stderr or
     Prefix with \t# on stdout */
  fprintf(stderr, "# %-4s locality: %5.1f%% (%ld/%ld)\n",
	  label, 100.0 * (double)loc / (double)tot, loc, tot);
}


static
void print_all_localities(int root, int has_mem,
			  const long vals[10])
{
  long totals[10] = { 0 };
  MPI_Reduce(vals, totals, 10, MPI_LONG, MPI_SUM, 0, MPI_COMM_WORLD);

  if (root == 0) {
    print_locality_line("NUMA", totals[0], totals[1]);
    print_locality_line("L3",   totals[2], totals[3]);
#ifdef HAVE_GPUS
    print_locality_line("GPU",  totals[4], totals[5]);
#endif
    print_locality_line("NIC",  totals[6], totals[7]);
    if (has_mem)
      print_locality_line("MEM", totals[8], totals[9]);
  }
}

/*
 * Avoid repeating the if (use_pci) ... else ... parsing logic
 * across the OpenMP GPU branch, non-OpenMP GPU branch, and NIC branch
 */
static
void eval_device_slice(hwloc_topology_t topo, int use_pci,
		       const char *buf_slice,
		       int (*fn)(hwloc_topology_t, char *, int),
		       int *loc_out, int *tot_out)
{
  char scratch[LONG_STR_SIZE], tokens[MAX_DEVS][32];
  const char *ptrs[MAX_DEVS];
  const char *src = buf_slice;

  if (!use_pci) {
    fn(topo, scratch, 1);
    src = scratch;
  }
  int n = parse_pci_list(src, tokens, MAX_DEVS);
  for (int j = 0; j < n; j++)
    ptrs[j] = tokens[j];
  eval_pci_locality(topo, ptrs, n, loc_out, tot_out);
}


int main(int argc, char *argv[])
{
  int rank, np, size;
  char hostname[MPI_MAX_PROCESSOR_NAME];

  MPI_Init(&argc, &argv);
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &np);
  MPI_Get_processor_name(hostname, &size);

  /* Command-line options */
  int verbose = 0;
  int mem = 0;
  int use_pci = 0;
  int loc = 0;
  int i;

  /* Get rid of compiler warning */
  (void) verbose;

  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "-v") == 0)
      verbose = 1;
    else if (strcmp(argv[i], "-mem") == 0)
      mem = 1;
    else if (strcmp(argv[i], "-pci") == 0)
      use_pci = 1;
    else if (strcmp(argv[i], "-loc") == 0)
      loc = 1;
    else if (strcmp(argv[i], "-h") == 0 ||
	     strcmp(argv[i], "-help") == 0) {
      if (rank == 0)
	printf(USAGE_STR, argv[0]);
      MPI_Finalize();
      return 0;
    } else {
      if (rank == 0) {
	fprintf(stderr, "Unknown option: %s\n", argv[i]);
	fprintf(stderr, USAGE_STR, argv[0]);
      }
      MPI_Finalize();
      return 1;
    }
  }

  /* Initialize hwloc topology once per MPI process */
  hwloc_topology_t topo;
  hwloc_topology_init(&topo);
  hwloc_topology_set_io_types_filter(topo, HWLOC_TYPE_FILTER_KEEP_IMPORTANT);
  hwloc_topology_load(topo);

  /* Trigger lazy NIC initialization across nodes before querying */
  if (np > 1) {
    int dst = (rank + 1) % np;
    int src = (rank - 1 + np) % np;
    int token = rank;
    MPI_Sendrecv_replace(&token, 1, MPI_INT, dst, 0, src, 0,
                         MPI_COMM_WORLD, MPI_STATUS_IGNORE);
  }

  char buf[LONG_STR_SIZE];
  int nc = 0;

  int ncpus  = get_cpu_count();
#ifdef HAVE_GPUS
  int ngpus  = get_gpu_count();
#endif
  int nnics  = get_nic_count();
  int nnumas = hwloc_get_nbobjs_by_type(topo, HWLOC_OBJ_NUMANODE);
  int nl3s   = hwloc_get_nbobjs_by_type(topo, HWLOC_OBJ_L3CACHE);

  /* Locality evaluation if (-loc) */
  int gpu_local  = 0, gpu_total  = 0;
  int nic_local  = 0, nic_total  = 0;
  int numa_local = 0, numa_total = 0;
  int l3_local   = 0, l3_total   = 0;

  /* MPI_Sendrecv_replace() and get_nic_count() run once
     on the main thread before #pragma omp parallel,
     safely opening the /dev/ file descriptors before
     threads inspect them */

#ifdef WITH_OMP
#ifdef HAVE_GPUS
#pragma omp parallel firstprivate(buf, nc) private(ncpus)	   \
  shared(rank, np, ngpus, nnics, nnumas, nl3s, topo, use_pci, loc) \
  reduction(+:gpu_local, gpu_total, nic_local, nic_total,	   \
	    numa_local, numa_total, l3_local, l3_total)
#else
#pragma omp parallel firstprivate(buf, nc) private(ncpus)   \
  shared(rank, np, nnics, nnumas, nl3s, topo, use_pci, loc) \
  reduction(+:nic_local, nic_total,			    \
  	    numa_local, numa_total, l3_local, l3_total)
#endif
  {
    int tid = omp_get_thread_num();
    ncpus = get_cpu_count();

    nc += sprintf(buf+nc, "%3d %3d %s %3d CPUs: ",
		  rank, tid, hostname, ncpus);
    nc += get_cpu_affinity(buf+nc);

#ifdef HAVE_GPUS
    nc += sprintf(buf + nc, "%3d %3d %s %3d GPUs: ",
		  rank, tid, hostname, ngpus);
    int gpu_off = nc;
    nc += get_gpu_affinity(topo, buf + nc, use_pci);
    if (loc) {
      int t_loc = 0, t_tot = 0;
      eval_device_slice(topo, use_pci, buf + gpu_off,
			get_gpu_affinity, &t_loc, &t_tot);
      gpu_local += t_loc;
      gpu_total += t_tot;
    }
#endif

    if (nnics > 0) {
      nc += sprintf(buf + nc, "%3d %3d %s %3d NICs: ",
		    rank, tid, hostname, nnics);
      int nic_off = nc;
      nc += get_nic_affinity(topo, buf + nc, use_pci);
      if (loc) {
	int t_loc = 0, t_tot = 0;
	eval_device_slice(topo, use_pci, buf + nic_off,
			  get_nic_affinity, &t_loc, &t_tot);
	nic_local += t_loc;
	nic_total += t_tot;
      }
    }

    if (loc) {
      int t_loc = 0, t_tot = 0;
      if (nnumas > 0) {
	eval_cpu_locality(topo, HWLOC_OBJ_NUMANODE, &t_loc, &t_tot);
	numa_local += t_loc;
	numa_total += t_tot;
      }
      if (nl3s > 0) {
	eval_cpu_locality(topo, HWLOC_OBJ_L3CACHE, &t_loc, &t_tot);
	l3_local += t_loc;
	l3_total += t_tot;
      }
    }

    printf("%s", buf);
  }
  /* Reset buffer after omp threads printed */
  nc = 0;
  buf[0] = '\0';

#else
  /*************************
   * Non-OpenMP
   *************************/

  nc += sprintf(buf + nc, "%3d %s %3d CPUs: ",
		rank, hostname, ncpus);
  nc += get_cpu_affinity(buf+nc);

  if (loc) {
    if (nnumas > 0)
      eval_cpu_locality(topo, HWLOC_OBJ_NUMANODE, &numa_local, &numa_total);
    if (nl3s > 0)
      eval_cpu_locality(topo, HWLOC_OBJ_L3CACHE, &l3_local, &l3_total);
  }

#ifdef HAVE_GPUS
  nc += sprintf(buf + nc, "%3d %s %3d GPUs: ",
		rank, hostname, ngpus);
  int gpu_off = nc;
  nc += get_gpu_affinity(topo, buf + nc, use_pci);
  if (loc)
    eval_device_slice(topo, use_pci, buf + gpu_off,
		      get_gpu_affinity, &gpu_local, &gpu_total);
#endif

  if (nnics > 0) {
    nc += sprintf(buf + nc, "%3d %s %3d NICs: ",
		  rank, hostname, nnics);
    int nic_off = nc;
    nc += get_nic_affinity(topo, buf + nc, use_pci);
    if (loc)
      eval_device_slice(topo, use_pci, buf + nic_off,
			get_nic_affinity, &nic_local, &nic_total);
  }
#endif

  long mem_local = 0, mem_total = 0;

  if (mem) {
    size_t map_size;
    void *ptr = alloc_mem(4 * 2 * MB, &map_size);
    if (ptr) {
      char mpol[LONG_STR_SIZE];
      get_mem_policy(mpol);

      size_t npages, psize;
      int numa = get_numa(getpid(), (uintptr_t)ptr, &npages, &psize);

      nc += sprintf(buf+nc, "%3d %s %3s NUMA: %d %s %zuKB\n",
		    rank, hostname, "", numa, mpol, psize);

      if (loc) {
	eval_mem_locality(topo, getpid(), (uintptr_t)ptr,
			  &mem_local, &mem_total);
      }
      munmap(ptr, map_size);
    }
  }

  printf("%s", buf);
  fflush(stdout);

  if (loc) {
    MPI_Barrier(MPI_COMM_WORLD);
    long vals[10] = { numa_local, numa_total,
		      l3_local,   l3_total,
		      gpu_local,  gpu_total,
		      nic_local,  nic_total,
		      mem_local,  mem_total };
    print_all_localities(rank, mem, vals);
  }

  hwloc_topology_destroy(topo);
  MPI_Finalize();

  return 0;
}
