#include <CoreGraphics/CGWindow.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Print the bounds (x y w h) of the largest on-screen window owned by the
 * given PID that is at least 640x500 (i.e. a remote desktop window, not a
 * dialog). Window titles are redacted without Screen Recording permission,
 * but bounds are not. */

int main(int argc, char** argv)
{
  if (argc < 2)
    return 2;

  long targetPid = strtol(argv[1], NULL, 10);

  CFArrayRef windows =
    CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,
                               kCGNullWindowID);
  if (windows == NULL)
    return 1;

  double bestArea = 0;
  int bx = 0, by = 0, bw = 0, bh = 0;

  for (CFIndex i = 0; i < CFArrayGetCount(windows); i++) {
    CFDictionaryRef info =
      (CFDictionaryRef)CFArrayGetValueAtIndex(windows, i);

    CFNumberRef pidRef =
      (CFNumberRef)CFDictionaryGetValue(info, kCGWindowOwnerPID);
    if (pidRef == NULL)
      continue;
    long pid;
    CFNumberGetValue(pidRef, kCFNumberLongType, &pid);
    if (pid != targetPid)
      continue;

    CFNumberRef layerRef =
      (CFNumberRef)CFDictionaryGetValue(info, kCGWindowLayer);
    if (layerRef == NULL)
      continue;
    long layer;
    CFNumberGetValue(layerRef, kCFNumberLongType, &layer);
    if (layer != 0)
      continue;

    CFDictionaryRef bounds =
      (CFDictionaryRef)CFDictionaryGetValue(info, kCGWindowBounds);
    if (bounds == NULL)
      continue;

    int x, y, w, h;
    CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(bounds, CFSTR("X")),
                     kCFNumberIntType, &x);
    CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(bounds, CFSTR("Y")),
                     kCFNumberIntType, &y);
    CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(bounds, CFSTR("Width")),
                     kCFNumberIntType, &w);
    CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(bounds, CFSTR("Height")),
                     kCFNumberIntType, &h);

    double area = (double)w * h;
    if (w >= 640 && h >= 500 && area > bestArea) {
      bestArea = area;
      bx = x; by = y; bw = w; bh = h;
    }
  }

  CFRelease(windows);

  if (bestArea == 0)
    return 1;

  printf("%d %d %d %d\n", bx, by, bw, bh);
  return 0;
}
