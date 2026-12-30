#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <inttypes.h>
#include <unistd.h>
#include <hwloc.h>
#include <mpi.h>
#include "affinity.h"


int parse_pci_list(const char *pci_str, char tokens[][32], int max_tokens)
{
  if (!pci_str || strncmp(pci_str, "none", 4) == 0) {
    return 0;
  }

  int count = 0;
  const char *p = pci_str;
  while (*p && count < max_tokens) {
    while (*p && isspace((unsigned char)*p))
      p++;
    if (!*p)
      break;

    int len = 0;
    while (p[len] && !isspace((unsigned char)p[len]) && len < 31) {
      tokens[count][len] = p[len];
      len++;
    }
    tokens[count][len] = '\0';
    count++;
    p += len;
  }
  return count;
}

int eval_pci_locality(hwloc_topology_t topo,
                      const char **pci_busids, int num_devices,
                      int *local_count, int *valid_count) {
  int local = 0;
  int valid = 0;

  if (!topo || num_devices <= 0 || !pci_busids) {
    if (local_count) *local_count = 0;
    if (valid_count) *valid_count = 0;
    return 0;
  }

  hwloc_cpuset_t cpuset = hwloc_bitmap_alloc();
  if ((hwloc_get_cpubind(topo, cpuset, HWLOC_CPUBIND_THREAD) < 0 &&
       hwloc_get_cpubind(topo, cpuset, HWLOC_CPUBIND_PROCESS) < 0) ||
      hwloc_bitmap_iszero(cpuset)) {
    hwloc_bitmap_free(cpuset);
    if (local_count)
      *local_count = 0;
    if (valid_count)
      *valid_count = 0;
    return -1;
  }

  for (int i = 0; i < num_devices; i++) {
    unsigned domain, bus, dev, func;
    if (!pci_busids[i] ||
	sscanf(pci_busids[i], "%x:%x:%x.%x",
	       &domain, &bus, &dev, &func) != 4) {
      continue;
    }

    /* When eval_pci_locality() searches hwloc for 0000:02:00.1
       (func == 1), if no exact (domain, bus, dev, func) PCIe
       object exists in hwloc, fall back to matching
       (domain, bus, dev, 0) (the physical base PCIe device
       on the same socket/NUMA domain) */
    hwloc_obj_t pcidev = NULL;
    hwloc_obj_t matched = NULL;
    hwloc_obj_t base_func0 = NULL;
    while ((pcidev = hwloc_get_next_pcidev(topo, pcidev)) != NULL) {
      if (pcidev->attr->pcidev.domain == domain &&
	  pcidev->attr->pcidev.bus    == bus &&
	  pcidev->attr->pcidev.dev    == dev) {
	if (pcidev->attr->pcidev.func == func) {
	  matched = pcidev;
	  break;
	}
	if (pcidev->attr->pcidev.func == 0) {
	  base_func0 = pcidev;
	}
      }
    }

    /* If an exact (domain, bus, dev, func) device was found,
       matched is non-NULL and the block is skipped.
       If no exact function match existed (!matched),
       it checks base_func0: if base_func0 is found,
       matched adopts it and proceeds; otherwise (!base_func0),
       it executes continue to skip the unmapped PCIe ID */
    if (!matched) {
      if (base_func0)
        matched = base_func0;
      else
        continue;
    }

    valid++;
    hwloc_obj_t ancestor = hwloc_get_non_io_ancestor_obj(topo, matched);
    if (ancestor && ancestor->cpuset &&
	hwloc_bitmap_intersects(cpuset, ancestor->cpuset)) {
      local++;
    }
  }

  hwloc_bitmap_free(cpuset);

  if (local_count)
    *local_count = local;
  if (valid_count)
    *valid_count = valid;
  return 0;
}

/*
 * Converts the process's cpuset into a hwloc_nodeset_t and
 * scans the matching VMA line in /proc/<pid>/numa_maps
 * for all N<node>=<pages> entries
 */
int eval_mem_locality(hwloc_topology_t topo,
		      pid_t pid, uintptr_t vma,
                      long *local_pages, long *total_pages)
{
  long local = 0;
  long total = 0;

  if (!topo) {
    if (local_pages) *local_pages = 0;
    if (total_pages) *total_pages = 0;
    return -1;
  }

  hwloc_cpuset_t cpuset = hwloc_bitmap_alloc();
  if (hwloc_get_cpubind(topo, cpuset, HWLOC_CPUBIND_PROCESS) < 0 ||
      hwloc_bitmap_iszero(cpuset)) {
    hwloc_bitmap_free(cpuset);
    if (local_pages) *local_pages = 0;
    if (total_pages) *total_pages = 0;
    return -1;
  }

  hwloc_nodeset_t nodeset = hwloc_bitmap_alloc();
  hwloc_cpuset_to_nodeset(topo, cpuset, nodeset);

  char filename[128];
  snprintf(filename, sizeof(filename), "/proc/%d/numa_maps", pid);
  FILE *fp = fopen(filename, "r");
  if (!fp) {
    perror("fopen");
    hwloc_bitmap_free(nodeset);
    hwloc_bitmap_free(cpuset);
    if (local_pages) *local_pages = 0;
    if (total_pages) *total_pages = 0;
    return -1;
  }

  char prefix[32];
  snprintf(prefix, sizeof(prefix), "%" PRIxPTR " ", vma);
  size_t prefix_len = strlen(prefix);

  char line[4096];
  while (fgets(line, sizeof(line), fp) != NULL) {
    if (strncmp(line, prefix, prefix_len) != 0)
      continue;

    /* Scan all N<node>=<pages> tokens on this VMA line */
    char *p = line + prefix_len;
    while (*p) {
      while (*p == ' ' || *p == '\t')
        p++;
      if (!*p || *p == '\n')
        break;

      if (*p == 'N' && isdigit((unsigned char)p[1])) {
        char *end_node = NULL;
        long node_id = strtol(p + 1, &end_node, 10);
        if (end_node && *end_node == '=' && isdigit((unsigned char)end_node[1])) {
          char *end_pages = NULL;
          long pages = strtol(end_node + 1, &end_pages, 10);
          if (pages > 0) {
            total += pages;
            if (node_id >= 0 && hwloc_bitmap_isset(nodeset, (unsigned)node_id)) {
              local += pages;
            }
          }
          p = end_pages;
          continue;
        }
      }

      /* Advance to next whitespace-delimited token */
      while (*p && *p != ' ' && *p != '\t' && *p != '\n')
        p++;
    }
    break;
  }

  fclose(fp);
  hwloc_bitmap_free(nodeset);
  hwloc_bitmap_free(cpuset);

  if (local_pages) *local_pages = local;
  if (total_pages) *total_pages = total;
  return 0;
}


/*
 * Because hwloc_get_next_obj_by_type() works uniformly for both
 * memory objects (HWLOC_OBJ_NUMANODE) and normal cache objects
 * (HWLOC_OBJ_L3CACHE), a single loop handles both domains and
 * finds the home domain with the maximum PU overlap
 */
int eval_cpu_locality(hwloc_topology_t topo,
		      hwloc_obj_type_t domain_type,
                      int *local_count, int *total_count) {
  if (!topo) {
    if (local_count) *local_count = 0;
    if (total_count) *total_count = 0;
    return -1;
  }

  hwloc_cpuset_t cpuset = hwloc_bitmap_alloc();
  if ((hwloc_get_cpubind(topo, cpuset, HWLOC_CPUBIND_THREAD) < 0 &&
       hwloc_get_cpubind(topo, cpuset, HWLOC_CPUBIND_PROCESS) < 0) ||
      hwloc_bitmap_iszero(cpuset)) {
    hwloc_bitmap_free(cpuset);
    if (local_count) *local_count = 0;
    if (total_count) *total_count = 0;
    return -1;
  }

  int total = hwloc_bitmap_weight(cpuset);
  int max_local = 0;

  hwloc_cpuset_t overlap = hwloc_bitmap_alloc();
  hwloc_obj_t obj = NULL;

  while ((obj = hwloc_get_next_obj_by_type(topo, domain_type, obj)) != NULL) {
    if (!obj->cpuset)
      continue;

    hwloc_bitmap_and(overlap, cpuset, obj->cpuset);
    int weight = hwloc_bitmap_weight(overlap);
    if (weight > max_local) {
      max_local = weight;
    }
  }

  hwloc_bitmap_free(overlap);
  hwloc_bitmap_free(cpuset);

  if (local_count) *local_count = max_local;
  if (total_count) *total_count = total;
  return 0;
}

/*
 * Computes node-wide physical core utilization (HWLOC_OBJ_CORE) across
 * all ranks in 'comm' sharing the same physical compute node.
 * Only node-local rank 0 populates non-zero (*used_cores, *total_cores)
 * so each physical node is counted once in a global MPI_Reduce.
 */
int eval_core_utilization(hwloc_topology_t topo,
			  hwloc_const_cpuset_t used_cpuset,
			  int allowed_only,
                          MPI_Comm comm,
			  int *used_cores, int *total_cores)
{
  if (used_cores) *used_cores = 0;
  if (total_cores) *total_cores = 0;

  if (!topo || !used_cpuset) {
    return -1;
  }

  MPI_Comm node_comm;
  MPI_Comm_split_type(comm, MPI_COMM_TYPE_SHARED, 0,
		      MPI_INFO_NULL, &node_comm);

  int node_rank, node_size;
  MPI_Comm_rank(node_comm, &node_rank);
  MPI_Comm_size(node_comm, &node_size);

  /* Serialize this rank's used_cpuset to a hex string */
  char *mask_str = NULL;
  hwloc_bitmap_asprintf(&mask_str, used_cpuset);
  int my_len = mask_str ? (int)strlen(mask_str) + 1 : 1;

  int max_len = 0;
  MPI_Allreduce(&my_len, &max_len, 1, MPI_INT, MPI_MAX, node_comm);

  char *send_buf = calloc(max_len, 1);
  if (mask_str) {
    memcpy(send_buf, mask_str, my_len);
    free(mask_str);
  }

  char *recv_buf = NULL;
  if (node_rank == 0) {
    recv_buf = calloc((size_t)node_size * (size_t)max_len, 1);
  }

  MPI_Gather(send_buf, max_len, MPI_CHAR,
             recv_buf, max_len, MPI_CHAR, 0, node_comm);
  free(send_buf);

  if (node_rank == 0) {
    hwloc_cpuset_t node_union = hwloc_bitmap_alloc();
    hwloc_cpuset_t tmp = hwloc_bitmap_alloc();

    for (int r = 0; r < node_size; r++) {
      const char *str = recv_buf + (size_t)r * (size_t)max_len;
      if (str[0] != '\0' && hwloc_bitmap_sscanf(tmp, str) == 0) {
        hwloc_bitmap_or(node_union, node_union, tmp);
      }
    }
    free(recv_buf);

    /* Count total physical cores and how many intersect node_union */
    int total = 0;
    int used = 0;

    hwloc_const_cpuset_t allowed = (allowed_only)
      ? hwloc_topology_get_allowed_cpuset(topo) : NULL;

    hwloc_obj_t core = NULL;
    while ((core = hwloc_get_next_obj_by_type(topo, HWLOC_OBJ_CORE, core))
	   != NULL) {
      if (!core->cpuset)
        continue;
      if (allowed && !hwloc_bitmap_intersects(allowed, core->cpuset))
	continue;
      total++;
      if (hwloc_bitmap_intersects(node_union, core->cpuset)) {
        used++;
      }
    }

    hwloc_bitmap_free(tmp);
    hwloc_bitmap_free(node_union);

    if (used_cores)
      *used_cores = used;
    if (total_cores)
      *total_cores = total;
  }

  MPI_Comm_free(&node_comm);
  return 0;
}
