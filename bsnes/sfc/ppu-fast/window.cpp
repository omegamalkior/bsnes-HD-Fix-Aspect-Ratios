auto PPU::Line::windowExpand(const PPU::IO::WindowLayer* layerWin, bool two, bool& expandL, bool& expandR) const -> void {
  expandL = true;
  expandR = true;
  if(ppufast.smw.cart || this->y >= 240) return;
  int rawL = two ? io.window.twoLeft : io.window.oneLeft;
  int rawR = two ? io.window.twoRight : io.window.oneRight;
  if(rawL >= rawR || (rawL != 0 && rawR != 255)) return;

  const int maxY = min(239, (int)ppufast.vdisp() - 1);
  for(int dir = -1; dir <= 1; dir += 2) {
    int prevL = rawL, prevR = rawR;
    for(int ny = (int)this->y + dir; ny >= 1 && ny <= maxY; ny += dir) {
      const auto& nio = ppufast.lines[ny].io;
      if(nio.displayDisable) break;
      if(!layerWin) {
        const auto& cw = io.col.window;
        const auto& ncw = nio.col.window;
        bool en = two ? ncw.twoEnable : ncw.oneEnable;
        bool inv = two ? (ncw.twoInvert == cw.twoInvert) : (ncw.oneInvert == cw.oneInvert);
        if(!en || !inv || (ncw.aboveMask == 0 && ncw.belowMask == 0)
        || ncw.aboveMask != cw.aboveMask || ncw.belowMask != cw.belowMask) break;
      } else {
        const PPU::IO::WindowLayer* nw = layerWin == &io.bg1.window ? &nio.bg1.window
                                       : layerWin == &io.bg2.window ? &nio.bg2.window
                                       : layerWin == &io.bg3.window ? &nio.bg3.window
                                       : layerWin == &io.bg4.window ? &nio.bg4.window
                                       : layerWin == &io.obj.window ? &nio.obj.window : nullptr;
        if(!nw) break;
        bool en = two ? nw->twoEnable : nw->oneEnable;
        bool inv = two ? (nw->twoInvert == layerWin->twoInvert) : (nw->oneInvert == layerWin->oneInvert);
        if(!en || !inv || (!nw->aboveEnable && !nw->belowEnable)) break;
      }
      int nL = two ? nio.window.twoLeft : nio.window.oneLeft;
      int nR = two ? nio.window.twoRight : nio.window.oneRight;
      if(nL > nR) break;
      if(abs(nL - prevL) > 24 || abs(nR - prevR) > 24) break;
      if(rawL == 0 && (nL > 0 || nR != rawR)) expandL = false;
      if(rawR == 255 && (nR < 255 || nL != rawL)) expandR = false;
      if((rawL != 0 || !expandL) && (rawR != 255 || !expandR)) return;
      prevL = nL, prevR = nR;
    }
  }
}

auto PPU::Line::renderWindow(PPU::IO::WindowLayer& self, bool enable,
                             bool output[1024], uint ws, bool stretch) -> void {
  uint width = 256 + 2 * ws;
  if(!enable || (!self.oneEnable && !self.twoEnable)) {
    memory::fill<bool>(output, width, 0);
    return;
  }

  int oneLeft  = io.window.oneLeft;
  int oneRight = io.window.oneRight;
  if (stretch) {
    oneLeft  = (oneLeft  << 1) - 128 + ws;
    oneRight = (oneRight << 1) - 128 + ws;
  } else {
    bool expandOneL = true, expandOneR = true;
    if (self.oneEnable) windowExpand(&self, false, expandOneL, expandOneR);
    if (expandOneL && oneLeft == 0) {
      oneLeft = -1;
    } else if (expandOneR && oneLeft == 255) {
      oneLeft = width;
    } else  {
      oneLeft += ws - ppufast.wsPan();
    }
    if (expandOneL && oneRight == 0) {
      oneRight = -1;
    } else if (expandOneR && oneRight == 255) {
      oneRight = width;
    } else  {
      oneRight += ws - ppufast.wsPan();
    } 
  }

  if(self.oneEnable && !self.twoEnable) {
    bool set = 1 ^ self.oneInvert, clear = !set;
    for(int x : range(width)) {
      output[x] = x >= oneLeft && x <= oneRight ? set : clear;
    }
    return;
  }

  int twoLeft  = io.window.twoLeft;
  int twoRight = io.window.twoRight;
  if (stretch) {
    twoLeft  = (twoLeft  << 1) - 128 + ws;
    twoRight = (twoRight << 1) - 128 + ws;
  } else { // extend edges
    bool expandTwoL = true, expandTwoR = true;
    if (self.twoEnable) windowExpand(&self, true, expandTwoL, expandTwoR);
    if (expandTwoL && twoLeft == 0) {
      twoLeft = -1;
    } else if (expandTwoR && twoLeft == 255) {
      twoLeft = width;
    } else  {
      twoLeft += ws - ppufast.wsPan();
    }
    if (expandTwoL && twoRight == 0) {
      twoRight = -1;
    } else if (expandTwoR && twoRight == 255) {
      twoRight = width;
    } else  {
      twoRight += ws - ppufast.wsPan();
    } 
  }

  if(self.twoEnable && !self.oneEnable) {
    bool set = 1 ^ self.twoInvert, clear = !set;
    for(int x : range(width)) {
      output[x] = x >= twoLeft && x <= twoRight ? set : clear;
    }
    return;
  }

  for(int x : range(width)) {
    bool oneMask = (x >= oneLeft && x <= oneRight) ^ self.oneInvert;
    bool twoMask = (x >= twoLeft && x <= twoRight) ^ self.twoInvert;
    switch(self.mask) {
    case 0: output[x] = (oneMask | twoMask) == 1; break;
    case 1: output[x] = (oneMask & twoMask) == 1; break;
    case 2: output[x] = (oneMask ^ twoMask) == 1; break;
    case 3: output[x] = (oneMask ^ twoMask) == 0; break;
    }
  }
}

auto PPU::Line::renderWindow(PPU::IO::WindowColor& self, uint mask, bool *output,
                             int oneLeft, int oneRight, int twoLeft, int twoRight,
                             uint scale, uint offset, uint ws) -> void {
  uint width = 256 + 2 * ws;
  bool set, clear;
  switch(mask) {
  case 0: memory::fill<bool>(output, width * scale * scale, 1); return;  //always
  case 1: set = 1, clear = 0; break;  //inside
  case 2: set = 0, clear = 1; break;  //outside
  case 3: memory::fill<bool>(output, width * scale * scale, 0); return;  //never
  }

  if(!self.oneEnable && !self.twoEnable) {
    memory::fill<bool>(output, width * scale * scale, clear);
    return;
  }

  if(self.oneEnable && !self.twoEnable) {
    if(self.oneInvert) set ^= 1, clear ^= 1;
    for(int x : range(width * scale)) {
      output[x+offset] = x >= oneLeft && x <= oneRight ? set : clear;
    }
    return;
  }

  if(self.twoEnable && !self.oneEnable) {
    if(self.twoInvert) set ^= 1, clear ^= 1;
    for(int x : range(width * scale)) {
      output[x+offset] = x >= twoLeft && x <= twoRight ? set : clear;
    }
    return;
  }

  for(int x : range(width * scale)) {
    bool oneMask = (x >= oneLeft && x <= oneRight) ^ self.oneInvert;
    bool twoMask = (x >= twoLeft && x <= twoRight) ^ self.twoInvert;
    switch(self.mask) {
    case 0: output[x+offset] = (oneMask | twoMask) == 1 ? set : clear; break;
    case 1: output[x+offset] = (oneMask & twoMask) == 1 ? set : clear; break;
    case 2: output[x+offset] = (oneMask ^ twoMask) == 1 ? set : clear; break;
    case 3: output[x+offset] = (oneMask ^ twoMask) == 0 ? set : clear; break;
    }
  }
}
