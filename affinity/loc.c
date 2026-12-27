#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <hwloc.h>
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

    hwloc_obj_t pcidev = NULL;
    hwloc_obj_t matched = NULL;
    while ((pcidev = hwloc_get_next_pcidev(topo, pcidev)) != NULL) {
      if (pcidev->attr->pcidev.domain == domain &&
	  pcidev->attr->pcidev.bus    == bus &&
	  pcidev->attr->pcidev.dev    == dev &&
	  pcidev->attr->pcidev.func   == func) {
	matched = pcidev;
	break;
      }
    }

    if (!matched) {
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
