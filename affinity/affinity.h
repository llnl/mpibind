/***********************************************************
 * Edgar A. Leon
 * Lawrence Livermore National Laboratory
 ***********************************************************/

#ifndef AFFINITY_H_INCLUDED
#define AFFINITY_H_INCLUDED

#include <unistd.h>
#include <inttypes.h>
#include <hwloc.h>

#define MB 1024*1024
#define SHORT_STR_SIZE 32
#define LONG_STR_SIZE 4096

#ifdef __cplusplus
extern "C" {
#endif

  int get_gpu_count(void);

  int get_gpu_pci_id(int dev);

  int get_gpu_affinity(hwloc_topology_t topo, char *buf, int use_pci);

  int get_gpu_info(int dev, char *buf);

  int get_gpu_info_all(char *buf);

  int get_cpu_count();

  int get_cpu_affinity(char *buf);

  int get_numa(pid_t pid, uintptr_t aligned_addr,
	       size_t *npages, size_t *pagesize);

  int get_mem_policy(char *mpol);

  size_t get_page_size(void);

  void* alloc_mem(size_t bytes, size_t *map_size);

  int get_nic_count(void);

  int get_nic_affinity(hwloc_topology_t topo, char *buf, int use_pci);

  int parse_pci_list(const char *pci_str,
		     char tokens[][32], int max_tokens);

  int eval_pci_locality(hwloc_topology_t topo,
			const char **pci_busids, int num_devices,
			int *local_count, int *valid_count);

  int eval_mem_locality(hwloc_topology_t topo,
			pid_t pid, uintptr_t vma,
			long *local_pages, long *total_pages);

  int eval_cpu_locality(hwloc_topology_t topo,
			hwloc_obj_type_t domain_type,
			int *local_count, int *total_count);

#ifdef MPI_VERSION
  int eval_core_utilization(hwloc_topology_t topo,
			    hwloc_const_cpuset_t used_cpuset,
			    int allowed_only,
			    MPI_Comm comm,
			    int *used_cores, int *total_cores);
#endif

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif
