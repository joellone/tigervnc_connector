#include <CoreGraphics/CGWindow.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>

/* Dump every on-screen window owned by the given PID: layer and bounds. */

int main(int argc, char** argv)
{
  if (argc < 2)
    return 2;

  long targetPid = strtol(argv[1], NULL, 10);

  CFArrayRef windows =
    CGWindowListCopyWindowInfo(kCGWindowListOptionAll, kCGNullWindowID);
  if (windows == NULL)
    return 1;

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

    long layer = -1;
    CFNumberRef layerRef =
      (CFNumberRef)CFDictionaryGetValue(info, kCGWindowLayer);
    if (layerRef != NULL)
      CFNumberGetValue(layerRef, kCFNumberLongType, &layer);

    int onscreen = 0;
    CFNumberRef onscreenRef =
      (CFNumberRef)CFDictionaryGetValue(info, kCGWindowIsOnscreen);
    if (onscreenRef != NULL)
      CFNumberGetValue(onscreenRef, kCFNumberIntType, &onscreen);

    int x = 0, y = 0, w = 0, h = 0;
    CFDictionaryRef bounds =
      (CFDictionaryRef)CFDictionaryGetValue(info, kCGWindowBounds);
    if (bounds != NULL) {
      CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(bounds, CFSTR("X")),
                       kCFNumberIntType, &x);
      CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(bounds, CFSTR("Y")),
                       kCFNumberIntType, &y);
      CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(bounds, CFSTR("Width")),
                       kCFNumberIntType, &w);
      CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(bounds, CFSTR("Height")),
                       kCFNumberIntType, &h);
    }

    printf("layer=%ld onscreen=%d bounds=%d %d %d %d\n",
           layer, onscreen, x, y, w, h);
  }

  CFRelease(windows);
  return 0;
}
