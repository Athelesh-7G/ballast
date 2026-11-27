#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
int main(int argc, char **argv){
  int create = (argc > 1 && !strcmp(argv[1], "create"));
  int fd = shm_open("/ballast_shm", create ? (O_RDWR|O_CREAT) : O_RDWR, 0666);
  if (fd < 0) { printf("shm_open(%s) FAILED: %s\n", create?"create":"read", strerror(errno)); return 1; }
  if (create) { fchmod(fd, 0666); if (ftruncate(fd, 4096) < 0) { printf("ftruncate FAILED: %s\n", strerror(errno)); return 1; } }
  char *p = mmap(0, 4096, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0);
  if (p == MAP_FAILED) { printf("mmap FAILED: %s\n", strerror(errno)); return 1; }
  if (create) { strcpy(p, "HELLO-FROM-NATIVE"); printf("native wrote: %s\n", p); fflush(stdout); sleep(120); }
  else for (int i = 0; i < 10; i++) { printf("container reads: '%s'\n", p); fflush(stdout); sleep(1); }
  return 0;
}
