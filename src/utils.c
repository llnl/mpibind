/******************************************************
 * Edgar A. Leon
 * Lawrence Livermore National Laboratory
 ******************************************************/
#include <stdio.h>
#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include <hwloc.h>
#include "mpibind-priv.h"
#include "mpibind.h"

/************************************************
 * Functions defined in internals.c
 ************************************************/
char *trim(char *str);

/************************************************
 * Utility functions provided by mpibind
 * targeting developers rather than end users.
 * End user functions are defined in mpibind.c
 ************************************************/

/*
 * Get hwloc API version
 */
void mpibind_get_hwloc_version(char *ver)
{
  unsigned version = hwloc_get_api_version();
  //printf("0x%x\n", version);
  sprintf(ver, "%d.%d.%d", version>>16, (version>>8)&0xff, version&0xff);
}

/*
 * Calculate the number of ints in a given range.
 * Output is 0 when range is invalid.
 * Example:
 *   Input range: 0-10,18
 *   Output: 12
 * If the input string contains a valid range,
 * the string will be overwritten with it.
 * Example:
 *   Input: '  1,3,4-8 x'
 *   Ouput: '1,3,4-8'
 */
int mpibind_range_nints(char *arg)
{
  if (arg == NULL)
    return 0;

  const char name[] = "mpibind_range_nints";
  const char delim[] = ",";

  /* Don't overwrite the input string when parsing it */
  char *str = strdup(arg);

  /* First token */
  char *token = strtok(str, delim);

  /* Output string */
  int nc=0, size=strlen(arg)+1;
  char out[size];

  int num=0, rc, begin, end;
  while (token != NULL) {
    rc = sscanf(token, "%d-%d", &begin, &end);
    //PRINT("token=%s rc=%d begin=%d end=%d\n", token, rc, begin, end);

    if (rc == 2 && end >= begin) {
      num += end - begin + 1;
      nc += snprintf(out+nc, size-nc, "%d-%d", begin, end);
    } else if (rc == 1) {
      num++;
      nc += snprintf(out+nc, size-nc, "%d", begin);
    } else {
      //PRINT("%s: Invalid range '%s'\n", name, token);
      num = 0;
      goto outlab;
    }

    token = strtok(NULL, delim);
    if (token != NULL)
      nc += snprintf(out+nc, size-nc, ",");
  }

  /* Copy at most n *bytes* */
  strncpy(arg, out, size);
  if (VERBOSE >= 1)
    PRINT("%s: %s -> %d\n", name, arg, num);

 outlab:
  free(str);
  return num;
}

/*
 * Get the restrict CPU or NUMA IDs from the input string.
 * If the string is a file path rather than an int range,
 * then look for the int range in the given file.
 *
 * Function returns 0 if a valid int rage is found
 * and 1 otherwise.
 */
int mpibind_parse_restrict_ids(char *restr, int len)
{
  if (restr == NULL)
    return 1;

  /* Check if this is a file path or an int range */
  if (mpibind_range_nints(restr) > 0)
    /* String has the restrict IDs */
    return 0;

  /* String has the name of a file that contains the IDs */
  char *str = trim(restr);
  FILE *fp = fopen(str, "r");
  if (fp == NULL)
    return 1;

  int rc = 1;
  char line[len];
  while ( feof(fp) == 0 ) {
    if (fgets(line, sizeof(line), fp) != NULL) {
      //printf("%lu: <%s>\n", strlen(str), str);

      if (mpibind_range_nints(line) > 0) {
	strncpy(restr, line, len);
	restr[len-1] = '\0';
	rc = 0;
	break;
      }
    }
  }

  fclose(fp);
  return rc;
}

/*
 * Get the OS PU ids of a set of logical Core ids.
 */
int mpibind_cores_to_pus(hwloc_topology_t topo, char *cores,
			 char *pus, int pus_str_size)
{
  hwloc_bitmap_t core_set, pu_set;
  if ( !(core_set = hwloc_bitmap_alloc()) ||
       !(pu_set = hwloc_bitmap_alloc()) ) {
    PRINT("hwloc_bitmap_alloc failed\n");
    return 1;
  }

  /*  Parse cpus into a bitmap list */
  if ( hwloc_bitmap_list_sscanf(core_set, cores) < 0)  {
    PRINT("Failed to read core list: %s\n", cores);
    return 1;
  }

  /* Don't use HWLOC_OBJ_CORE directly:
     A flattened topology may not have objects of that type!
     Get the type or depth using mpibind functions */
  int core_depth = mpibind_get_core_depth(topo);

  hwloc_obj_t core;
  int i = hwloc_bitmap_first(core_set);
  while (i >= 0) {
    core = hwloc_get_obj_by_depth(topo, core_depth, i);
    if ( !core ) {
      PRINT("WARN: Logical core %d not in topology\n", i);
      return 1;
    }

    hwloc_bitmap_or(pu_set, pu_set, core->cpuset);
    i = hwloc_bitmap_next(core_set, i);
  }

  /* Write result as a string */
  hwloc_bitmap_list_snprintf(pus, pus_str_size, pu_set);

  hwloc_bitmap_free(pu_set);
  hwloc_bitmap_free(core_set);

  return 0;
}

/*
 * Parse mpibind plugin options
 *
 * Return NULL when option is valid,
 * otherwise a string with error message.
 */
char* mpibind_parse_opt(const char *opt, mpibind_opts_t *opts)
{
  int rc = 0;

  if (strcmp(opt, "debug") == 0) {
    opts->debug = 1;
  }
  else if (strncmp(opt, "gpu", 3) == 0) {
    opts->gpu_optim = 1;
    /* Parse options if any */
    sscanf(opt+3, ":%d", &(opts->gpu_optim));
    if (opts->gpu_optim < 0 || opts->gpu_optim > 1)
      rc = 2;
  }
  else if (strncmp(opt, "greedy", 6) == 0) {
    opts->greedy = 1;
    /* Parse options if any */
    sscanf(opt+6, ":%d", &(opts->greedy));
    if (opts->greedy < 0 || opts->greedy > 1)
      rc = 2;
  }
  else if (strncmp(opt, "h", 1) == 0) {
    rc = 1;
  }
  else if (strncmp(opt, "master", 6) == 0) {
    opts->master = 1;
    sscanf(opt+6, ":%d", &(opts->master));
    if (opts->master < 0 || opts->master > 1)
      rc = 2;
  }
  else if (strcmp(opt, "off") == 0) {
    opts->turn_on = 0;
  }
  else if (strcmp(opt, "omp_places") == 0) {
    opts->omp_places = 1;
  }
  else if (strcmp(opt, "omp_proc_bind") == 0) {
    opts->omp_proc_bind = 1;
  }
  else if (strcmp(opt, "on") == 0) {
    opts->turn_on = 1;
  }
  else if (sscanf(opt, "smt:%d", &(opts->smt)) == 1) {
    if (opts->smt <= 0)
      rc = 2;
  }
  else if (strcmp(opt, "verbose") == 0) {
    opts->verbose = 1;
  }
  else if (strcmp(opt, "visdevs") == 0) {
    opts->visible_devices = 1;
  }
  else if (strncmp(opt, "v", 1) == 0) {
    opts->verbose = 1;
    /* Parse options if any */
    sscanf(opt+1, ":%d", &(opts->verbose));
    if (opts->verbose < 0)
      rc = 2;
  }
  else {
    rc = 3;
  }

  if (rc > 0) {
    char *str = malloc(sizeof(char) * LONG_STR_SIZE);
    str[0] = '\0';

    if (rc == 1)
      snprintf(str, LONG_STR_SIZE, usage_str);
    else if (rc == 2)
      snprintf(str, LONG_STR_SIZE, "Invalid option value '%s'", opt);
    else if (rc == 3)
      snprintf(str, LONG_STR_SIZE, "Unknown option '%s'", opt);

    return str;
  } else
    return NULL;
}

/*
 * Centralizes the defaults currently hardcoded in flux_plugin_init()
 */
void mpibind_opts_init(mpibind_opts_t *opts)
{
  /* When value is -1, use mpibind default value */
  opts->smt = -1;
  opts->greedy = -1;
  opts->gpu_optim = -1;
  opts->nthreads = 0;
  opts->verbose = 0;
  opts->debug = 0;
  /* master = 0: Stay within flux-given node resources
     master = 1: mpibind takes all the resources of a node */
  /* Default is master=0: Overwritting Flux behavior may
     have unexpected consequences.
     This option is actually not necessary, because Flux
     users should use '--exclusive' in their run commands
     if they want mpibind to apply to all of the resources
     of a node. But, I'm keeping this option just in case. */
  opts->master = 0;
  /* -1 for unset, 0 for off, 1 for on */
  opts->turn_on = -1;
  /* By default mpibind sets the environment variables, i.e.,
     (do not disable setting the variables) */
  opts->omp_proc_bind = 0;
  opts->omp_places = 0;
  opts->visible_devices = 0;
}

/*
 * Handles tokenizing comma-separated strings so neither plugin
 * has to write strtok_r boilerplate
 */
char *mpibind_parse_options(const char *optstr, mpibind_opts_t *opts)
{
  if (!optstr || !opts)
    return NULL;

  /* Don't overwrite the original string */
  char *copy = strdup(optstr);
  if (!copy)
    return strdup("Out of memory parsing options");

  char *saveptr = NULL;
  char *tok = strtok_r(copy, ",", &saveptr);
  while (tok) {
    char *err = mpibind_parse_opt(tok, opts);
    if (err) {
      free(copy);
      return err;
    }
    tok = strtok_r(NULL, ",", &saveptr);
  }

  free(copy);
  return NULL;
}

/*
 * Apply parsed plugin options (smt, greedy, gpu_optim)
 * to an mpibind handle.
 * Returns 0 on success, non-zero if any libmpibind setter fails.
 */
int mpibind_apply_opts(mpibind_t *mph, const mpibind_opts_t *opts)
{
  if (opts->smt > 0 && mpibind_set_smt(mph, opts->smt) != 0)
    return 1;
  if (opts->greedy >=0 && mpibind_set_greedy(mph, opts->greedy) != 0)
    return 1;
  if (opts->gpu_optim >=0 && mpibind_set_gpu_optim(mph, opts->gpu_optim) != 0)
    return 1;
  if (opts->nthreads > 0 && mpibind_set_nthreads(mph, opts->nthreads) != 0)
    return 1;

  return 0;
}

/*
 * Return 1 if the plugin should skip setting 'var_name' per 'opts',
 * 0 otherwise
 */
int mpibind_env_var_skip(const char *var_name, const mpibind_opts_t *opts)
{
  if (!var_name || !opts)
    return 0;
  if (opts->omp_places && strcmp(var_name, "OMP_PLACES") == 0)
    return 1;
  if (opts->omp_proc_bind && strcmp(var_name, "OMP_PROC_BIND") == 0)
    return 1;
  if (opts->visible_devices && strstr(var_name, "VISIBLE_DEVICES") != NULL)
    return 1;
  return 0;
}
