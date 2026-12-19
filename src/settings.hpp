#pragma once

struct WindowGeometry {
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;
};

bool LoadWindowGeometry(WindowGeometry& out);
void SaveWindowGeometry(const WindowGeometry& geo);