/***********************************************************
 * Edgar A. Leon
 * Lawrence Livermore National Laboratory
 ***********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <unistd.h>
#include <limits.h>
#include <libgen.h> /* for basename() */
#include <hwloc.h>

#define MAX_NICS 16
#define NIC_NAME_LEN 64

/*
 * Resolves uverbs<N> -> mlx5_0 / hfi1_0 via sysfs
 */
static
void resolve_uverbs_name(const char *uverbs_dev,
			 char *out_name, size_t len)
{
  char sysfs_path[PATH_MAX];
  snprintf(sysfs_path, sizeof(sysfs_path),
	   "/sys/class/infiniband_verbs/%s/ibdev", uverbs_dev);

  FILE *fp = fopen(sysfs_path, "r");
  if (fp) {
    if (fgets(out_name, len, fp)) {
      out_name[strcspn(out_name, "\r\n")] = '\0';
      fclose(fp);
      return;
    }
    fclose(fp);
  }
  snprintf(out_name, len, "%s", uverbs_dev);
}

/*
 * Scans /proc/self/fd and returns deduplicated active NIC names
 */
static
int scan_active_nics(char nics[MAX_NICS][NIC_NAME_LEN])
{
  DIR *dir = opendir("/proc/self/fd");
  if (!dir) {
    return 0;
  }

  int count = 0;
  struct dirent *entry;
  char fd_path[PATH_MAX];
  char target[PATH_MAX];

  while ((entry = readdir(dir)) != NULL) {
    if (entry->d_name[0] == '.') continue;

    snprintf(fd_path, sizeof(fd_path), "/proc/self/fd/%s", entry->d_name);
    ssize_t n = readlink(fd_path, target, sizeof(target) - 1);
    if (n <= 0) continue;
    target[n] = '\0';

    char resolved_nic[NIC_NAME_LEN] = {0};

    /* HPE Slingshot: /dev/cxi0, /dev/cxi1, ... */
    if (strncmp(target, "/dev/cxi", 8) == 0 && isdigit((unsigned char)target[8])) {
      snprintf(resolved_nic, sizeof(resolved_nic), "%s", target + 5);
    }
    /* NVIDIA InfiniBand / RoCE / IB verbs: /dev/infiniband/uverbs0, ... */
    else if (strncmp(target, "/dev/infiniband/uverbs", 22) == 0) {
      resolve_uverbs_name(target + 16, resolved_nic, sizeof(resolved_nic));
    }
    /* Cornelis Omni-Path (PSM2/OPX): /dev/hfi1_0, /dev/hfi1_1, ... */
    else if (strncmp(target, "/dev/hfi1_", 10) == 0 && isdigit((unsigned char)target[10])) {
      snprintf(resolved_nic, sizeof(resolved_nic), "%s", target + 5);
    }

    if (resolved_nic[0] != '\0') {
      int duplicate = 0;
      for (int i = 0; i < count; i++) {
	if (strcmp(nics[i], resolved_nic) == 0) {
	  duplicate = 1;
	  break;
	}
      }
      if (!duplicate && count < MAX_NICS) {
	snprintf(nics[count++], NIC_NAME_LEN, "%s", resolved_nic);
      }
    }
  }

  closedir(dir);
  return count;
}

static
int lookup_nic_pci_sysfs(const char *nic_name, char *busid, size_t len)
{
  char sysfs_link[PATH_MAX];
  char target[PATH_MAX];

  if (strncmp(nic_name, "cxi", 3) == 0) {
    snprintf(sysfs_link, sizeof(sysfs_link), "/sys/class/cxi/%s/device", nic_name);
  } else {
    snprintf(sysfs_link, sizeof(sysfs_link), "/sys/class/infiniband/%s/device", nic_name);
  }

  ssize_t n = readlink(sysfs_link, target, sizeof(target) - 1);
  if (n <= 0) {
    return -1;
  }
  target[n] = '\0';

  /* Extract trailing "0000:c1:00.0" component from
     "../../../0000:c1:00.0" */
  const char *base = strrchr(target, '/');
  base = base ? base + 1 : target;

  unsigned domain, bus, dev, func;
  if (sscanf(base, "%x:%x:%x.%x", &domain, &bus, &dev, &func) != 4) {
    return -1;
  }

  snprintf(busid, len, "%04x:%02x:%02x.%01x", domain, bus, dev, func);
  return 0;
}

/*
 * Maps logical NIC name (e.g., cxi0) to
 * PCIe Bus ID (e.g., 0000:01:00.0) via hwloc
 */
static
int lookup_nic_pci_busid(hwloc_topology_t topo, const char *nic_name,
			 char *busid, size_t len) {
  hwloc_obj_t osdev = NULL;
  while ((osdev = hwloc_get_next_osdev(topo, osdev)) != NULL) {
    if (osdev->name && strcmp(osdev->name, nic_name) == 0) {
      hwloc_obj_t parent = osdev->parent;
      while (parent) {
	if (parent->type == HWLOC_OBJ_PCI_DEVICE) {
	  snprintf(busid, len, "%04x:%02x:%02x.%01x",
		   parent->attr->pcidev.domain,
		   parent->attr->pcidev.bus,
		   parent->attr->pcidev.dev,
		   parent->attr->pcidev.func);
	  return 0;
	}
	parent = parent->parent;
      }
    }
  }

  return lookup_nic_pci_sysfs(nic_name, busid, len);
}

/*
 * Returns the number of active OS-bypass NICs bound to this process
 */
int get_nic_count(void)
{
  char nics[MAX_NICS][NIC_NAME_LEN];
  return scan_active_nics(nics);
}

/*
 * Appends active NICs to `buf` and returns characters written.
 *   use_pci == 0 (DEV_FMT_NAME): prints logical name (e.g., "cxi0\n")
 *   use_pci != 0 (DEV_FMT_PCI) : prints PCI Bus ID   (e.g., "0000:01:00.0\n")
 */
int get_nic_affinity(hwloc_topology_t topo, char *buf, int use_pci)
{
  char nics[MAX_NICS][NIC_NAME_LEN];
  int nic_count = scan_active_nics(nics);

  if (nic_count == 0) {
    return sprintf(buf, "none\n");
  }

  int nc = 0;
  for (int i = 0; i < nic_count; i++) {
    char busid[32];
    if (use_pci && topo &&
	lookup_nic_pci_busid(topo, nics[i], busid,
			     sizeof(busid)) == 0) {
      nc += sprintf(buf + nc, "%s%s", busid,
		    (i < nic_count - 1) ? " " : "");
    } else {
      nc += sprintf(buf + nc, "%s%s", nics[i],
		    (i < nic_count - 1) ? " " : "");
    }
  }
  nc += sprintf(buf + nc, "\n");

  return nc;
}
