/***********************************************************
 * Edgar A. Leon
 * Lawrence Livermore National Laboratory
 *
 * Assisted by Gemini (Google AI)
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

#define USAGE_STR "Usage: %s [-mem] [-pci] [-loc] [-proc] [-alloc] [-help]\n"
#define PRINT_FMT "# %-4s %11s: %5.1f%% (%ld/%ld)"
#define MAX_DEVS 32

enum {
  LOC_NUMA_L = 0, LOC_NUMA_T,
  LOC_L3_L,       LOC_L3_T,
  LOC_GPU_L,      LOC_GPU_T,
  LOC_NIC_L,      LOC_NIC_T,
  LOC_MEM_L,      LOC_MEM_T,
  LOC_CORE_U,     LOC_CORE_T,
  LOC_BG_UNBOUND,
  LOC_NUM_VALS
};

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
  fprintf(stderr, PRINT_FMT"\n", label, "locality",
	  100.0 * (double)loc / (double)tot, loc, tot);
}

static
void print_all_localities(int root, int has_mem,
			  const long vals[LOC_NUM_VALS])
{
  long totals[LOC_NUM_VALS] = { 0 };
  MPI_Reduce(vals, totals, LOC_NUM_VALS, MPI_LONG, MPI_SUM,
	     0, MPI_COMM_WORLD);

  if (root == 0) {
    print_locality_line("NUMA", totals[LOC_NUMA_L], totals[LOC_NUMA_T]);
    print_locality_line("L3",   totals[LOC_L3_L], totals[LOC_L3_T]);
#ifdef HAVE_GPUS
    print_locality_line("GPU",  totals[LOC_GPU_L], totals[LOC_GPU_T]);
#endif
    print_locality_line("NIC",  totals[LOC_NIC_L], totals[LOC_NIC_T]);
    if (has_mem)
      print_locality_line("MEM", totals[LOC_MEM_L], totals[LOC_MEM_T]);
    if (totals[LOC_CORE_T] > 0) {
      fprintf(stderr, PRINT_FMT"%s\n", "Core", "utilization",
              100.0 * (double)totals[LOC_CORE_U] / (double)totals[LOC_CORE_T],
              totals[LOC_CORE_U], totals[LOC_CORE_T],
	      (totals[LOC_BG_UNBOUND] > 0) ? " [background threads unbound]" : "");
    }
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
  int i;
  int mem = 0, use_pci = 0, loc = 0, proc = 0, alloc_only = 0;

  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "-mem") == 0)
      mem = 1;
    else if (strcmp(argv[i], "-pci") == 0)
      use_pci = 1;
    else if (strcmp(argv[i], "-loc") == 0)
      loc = 1;
    else if (strcmp(argv[i], "-proc") == 0)
      proc = 1;
    else if (strcmp(argv[i], "-alloc") == 0)
      alloc_only = 1;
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
  /* Get the whole node, even the disallowed resources */
  hwloc_topology_set_flags(topo,
			   HWLOC_TOPOLOGY_FLAG_INCLUDE_DISALLOWED);
  /* Keep I/O devices, e.g., NIC and GPU */
  hwloc_topology_set_io_types_filter(topo,
				     HWLOC_TYPE_FILTER_KEEP_IMPORTANT);
  hwloc_topology_load(topo);
  hwloc_cpuset_t rank_used_cpuset = hwloc_bitmap_alloc();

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

#ifdef HAVE_GPUS
  int ngpus  = get_gpu_count();
#endif
  int ncpus  = get_cpu_count();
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
  shared(rank, np, ngpus, nnics, nnumas, nl3s, topo, use_pci,	   \
	 loc, rank_used_cpuset)					   \
  reduction(+:gpu_local, gpu_total, nic_local, nic_total,	   \
	    numa_local, numa_total, l3_local, l3_total)
#else
#pragma omp parallel firstprivate(buf, nc) private(ncpus)   \
  shared(rank, np, nnics, nnumas, nl3s, topo, use_pci,	    \
	 loc, rank_used_cpuset)				    \
  reduction(+:nic_local, nic_total,			    \
  	    numa_local, numa_total, l3_local, l3_total)
#endif
  {
    int tid = omp_get_thread_num();
    ncpus = get_cpu_count();

    nc += sprintf(buf+nc, "%3d %3d %s %3d CPUs: ",
		  rank, tid, hostname, ncpus);
    nc += get_cpu_affinity(buf+nc);

    if (loc) {
      hwloc_cpuset_t t_cpuset = hwloc_bitmap_alloc();
      if (hwloc_get_cpubind(topo, t_cpuset, HWLOC_CPUBIND_THREAD) == 0) {
#pragma omp critical
	{
	  hwloc_bitmap_or(rank_used_cpuset, rank_used_cpuset, t_cpuset);
	}
      }
      hwloc_bitmap_free(t_cpuset);
    }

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
    hwloc_get_cpubind(topo, rank_used_cpuset, HWLOC_CPUBIND_THREAD);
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
    int bg_unbound = 0;
    if (proc) {
      hwloc_cpuset_t proc_cpuset = hwloc_bitmap_alloc();
      if (hwloc_get_cpubind(topo, proc_cpuset,
			    HWLOC_CPUBIND_PROCESS) == 0) {
	if (!hwloc_bitmap_isincluded(proc_cpuset, rank_used_cpuset))
	  bg_unbound = 1;
	hwloc_bitmap_or(rank_used_cpuset, rank_used_cpuset, proc_cpuset);
      }
      hwloc_bitmap_free(proc_cpuset);
    }

    MPI_Barrier(MPI_COMM_WORLD);
    int cores_used = 0, cores_total = 0;
    eval_core_utilization(topo, rank_used_cpuset, alloc_only,
			  MPI_COMM_WORLD, &cores_used, &cores_total);

    long vals[LOC_NUM_VALS] =
      {
       [LOC_NUMA_L]     = numa_local, [LOC_NUMA_T] = numa_total,
       [LOC_L3_L]       = l3_local,   [LOC_L3_T]   = l3_total,
       [LOC_GPU_L]      = gpu_local,  [LOC_GPU_T]  = gpu_total,
       [LOC_NIC_L]      = nic_local,  [LOC_NIC_T]  = nic_total,
       [LOC_MEM_L]      = mem_local,  [LOC_MEM_T]  = mem_total,
       [LOC_CORE_U]     = cores_used, [LOC_CORE_T] = cores_total,
       [LOC_BG_UNBOUND] = bg_unbound
      };
    print_all_localities(rank, mem, vals);
  }

  hwloc_bitmap_free(rank_used_cpuset);
  hwloc_topology_destroy(topo);
  MPI_Finalize();

  return 0;
}
