#include <stdio.h>
#include <errno.h>
#include <core/xdgdirs.h>
int main() {
  errno = 0;
  int r = core::mkdir_p("/tmp/mktest_a/b", 0755); // 首次创建
  printf("first:  ret=%d errno=%d\n", r, errno);
  errno = 0;
  r = core::mkdir_p("/tmp/mktest_a/b", 0755);     // 目录已存在
  printf("second: ret=%d errno=%d (EEXIST=%d)\n", r, errno, EEXIST);
  return 0;
}
