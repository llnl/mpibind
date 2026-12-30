/***********************************************************
 * Edgar A. Leon
 * Lawrence Livermore National Laboratory
 ***********************************************************/

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <hwloc.h>
#include <cuda_runtime.h>      /* Documentation in hip_runtime_api.h */
#include "affinity.h"          /* Do not perform name mangling */


/*
 * Looks up the short OS GPU name (e.g., "rsmi0", "nvml0", or "renderD128")
 * in hwloc matching a given PCIe Bus ID ("0000:02:00.0").
 * Returns 0 on success, -1 if not found.
 */
static
int lookup_gpu_os_name(hwloc_topology_t topo, const char *pci_busid,
		       char *out_name, size_t len) {
  unsigned domain, bus, dev, func;
  if (sscanf(pci_busid, "%x:%x:%x.%x", &domain, &bus, &dev, &func) != 4) {
    return -1;
  }
  
  hwloc_obj_t osdev = NULL;
  const char *fallback_drm = NULL;
  unsigned part_idx = 0; 
  
  while ((osdev = hwloc_get_next_osdev(topo, osdev)) != NULL) {
    if (osdev->attr->osdev.type != HWLOC_OBJ_OSDEV_GPU || !osdev->name) {
      continue;
    }
    
    /* Find enclosing PCIe device */
    hwloc_obj_t parent = osdev->parent;
    while (parent && parent->type != HWLOC_OBJ_PCI_DEVICE) {
      parent = parent->parent;
    }

    if (!parent ||
	parent->attr->pcidev.domain != domain ||
	parent->attr->pcidev.bus    != bus ||
	parent->attr->pcidev.dev    != dev) {
      continue;
    }

    /* Exact PCI function match (standard SPX mode 
       or distinct PCI functions) */
    if (parent->attr->pcidev.func == func) {
      /* Prefer rsmi<N> or nvml<N> over DRM names (card<N>/renderD<N>) */
      if (strncmp(osdev->name, "rsmi", 4) == 0 ||
	  strncmp(osdev->name, "nvml", 4) == 0) {
	snprintf(out_name, len, "%s", osdev->name);
	return 0;
      }
      if (!fallback_drm) {
	fallback_drm = osdev->name;
      }
    }
    /* Partitioned GPU mode (TPX/CPX): 
       all rsmi<N> partitions sit under func 0 */
    else if (parent->attr->pcidev.func == 0 &&
	     (strncmp(osdev->name, "rsmi", 4) == 0 ||
	      strncmp(osdev->name, "nvml", 4) == 0)) {
      if (part_idx == func) {
	snprintf(out_name, len, "%s", osdev->name);
	return 0;
      }
      part_idx++;
    }
  }
  
  if (fallback_drm) {
    snprintf(out_name, len, "%s", fallback_drm);
    return 0;
  }
  
  return -1;
}

int get_gpu_count(void) {
  /* Surprinsingly, I must set 'count' to zero before
     passing it to cudaGetDeviceCount(&count)
     If CUDA_VISIBLE_DEVICES is set to '', calling
     this function will not set a value for count.
     Then, count will be used uninitialized and
     most likely the program will segfault */
  int num_gpus = 0;
  
  if (cudaGetDeviceCount(&num_gpus) != cudaSuccess)
    return 0;

#if 1
  /* Force full HSA/HIP runtime initialization before get_cpu_affinity() 
     (inside #ifdef HAVE_GPUS, right after MPI_Sendrecv_replace()):
     Calling cudaFree(0) (or calling get_gpu_count() + 
     cudaDeviceGetPCIBusId()) triggers full ROCm/CUDA runtime 
     initialization immediately after MPI_Init() */ 
  if (num_gpus > 0) {
    cudaError_t err = cudaDeviceSynchronize();
    if (err != cudaSuccess)
      fprintf(stderr, "cudaDeviceSynchronize() failed: %s\n",
	      cudaGetErrorString(err));
  }
#endif
  
  return num_gpus;
}

int get_gpu_pci_busid(int dev)
{
  int value = -1;
  cudaError_t err = cudaDeviceGetAttribute(&value, cudaDevAttrPciBusId, dev);

  if ( err )
    fprintf(stderr, "Could not get PCI ID for GPU %d\n", dev);

  return value;
}

int get_gpu_affinity(hwloc_topology_t topo, char *buf, int use_pci)
{
  int count = 0;
  if (cudaGetDeviceCount(&count) != cudaSuccess || count == 0) {
    return sprintf(buf, "none\n");
  }

  int nc = 0;
  for (int i = 0; i < count; i++) {
    char busid[32];
    if (cudaDeviceGetPCIBusId(busid, sizeof(busid), i) != cudaSuccess) {
      continue;
    }
    
    /* Normalize busid to lowercase (CUDA sometimes returns uppercase hex) */
    for (char *p = busid; *p; p++) {
      *p = (char)tolower((unsigned char)*p);
    }
    
    char os_name[64];
    if (!use_pci && topo && 
	lookup_gpu_os_name(topo, busid, os_name, sizeof(os_name)) == 0) {
      nc += sprintf(buf + nc, "%s%s", os_name, (i < count - 1) ? " " : "");
    } else {
      nc += sprintf(buf + nc, "%s%s", busid, (i < count - 1) ? " " : "");
    }
  }
  nc += sprintf(buf + nc, "\n");

  return nc;
}


int get_gpu_info(int devid, char *buf)
{
  cudaDeviceProp prop;
  cudaError_t err;
  int nc = 0;

  err = cudaGetDeviceProperties(&prop, devid);
  if ( err ) {
    fprintf(stderr, "Could not get info for GPU %d\n", devid);
    return -1;
  }

  int clockRate;
  err = cudaDeviceGetAttribute(&clockRate, cudaDevAttrClockRate, devid);
  if ( err ) {
    fprintf(stderr, "Could not get clock rate for GPU %d\n", devid);
    return -1;
  }
  float ghz = clockRate / 1e6f;

#if 1
  nc += sprintf(buf+nc, "\tName: %s\n", prop.name);
  nc += sprintf(buf+nc, "\tPCI domain ID 0x%x\n", prop.pciDomainID);
  nc += sprintf(buf+nc, "\tPCI bus ID: 0x%x\n", prop.pciBusID);
  nc += sprintf(buf+nc, "\tPCI device ID 0x%x\n", prop.pciDeviceID);
  nc += sprintf(buf+nc, "\tMemory: %lu GB\n", prop.totalGlobalMem >> 30);
  nc += sprintf(buf+nc, "\tMultiprocessor count: %d\n", prop.multiProcessorCount);
  nc += sprintf(buf+nc, "\tClock rate: %.3f Ghz\n", ghz);
  nc += sprintf(buf+nc, "\tCompute capability: %d.%d\n",
		prop.major, prop.minor);
  nc += sprintf(buf+nc, "\tECC enabled: %d\n", prop.ECCEnabled);
#else
  nc += sprintf(buf+nc, "\t0x%.2x: %s, %lu GB Mem, "
		"%d Multiprocessors, %.3f GHZ, %d.%d CC\n",
		prop.pciBusID, prop.name, prop.totalGlobalMem >> 30,
		prop.multiProcessorCount, ghz, prop.major, prop.minor);
#endif

  return nc;
}


int get_gpu_info_all(char *buf)
{
  cudaError_t err;
  int i, myid, count=0;
  int nc=0;

  err = cudaGetDeviceCount(&count);
  if ( err ) {
    fprintf(stderr, "Get device count failed\n");
    return -1;
  }

  err = cudaGetDevice(&myid);
  if ( err ) {
    fprintf(stderr, "Get default device failed\n");
    return -1;
  }

  char pcibusid[SHORT_STR_SIZE];
  err = cudaDeviceGetPCIBusId(pcibusid, sizeof(pcibusid), myid);
  if ( err ) {
    fprintf(stderr, "Get device PCI Bus ID failed");
    return -1;
  }

  nc += sprintf(buf+nc, "\tDefault device: %s\n", pcibusid);

  for (i=0; i<count; i++) {
    //nc += sprintf(buf+nc, "\t--\n");
    nc += get_gpu_info(i, buf+nc);
  }

  return nc;
}
