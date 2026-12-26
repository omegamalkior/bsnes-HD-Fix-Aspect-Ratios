//built-in widescreen support for The Legend of Zelda: A Link to the Past (and hacks of it) on the
//overworld and indoors. nothing here changes the game program.
//
//the overworld background maps in video memory are only 512 pixels wide, and the game keeps only the
//part around the original 256 pixel picture up to date: further out they hold scenery left over from
//earlier camera positions. the game itself holds the layout of the whole area it is in, as a grid of
//16x16 blocks in work RAM ($7E2000 for BG2, $7E4000 for BG1, 64 blocks per row), and the ROM holds
//what 8x8 tiles each block is made of ($0F8000, four tilemap words per block; $3D8000 in expanded
//overworld hacks). the side areas are drawn from those instead of from video memory; parts beyond
//the edges of the area are left empty.
//
//this is only done while it provably matches: every frame, the original picture is rebuilt from the
//same data and compared with what is in video memory. if they differ (another game, a hack that
//moved the tables, dungeons, transitions between areas), the side areas are drawn as usual.

auto PPU::zeldaPower() -> void {
  zelda = {};
  auto& rom = cartridge.rom;
  if(rom.size() < 0x80000) return;
  //LoROM header title (USA/EUR/Redux "THE LEGEND OF ZELDA", JP "ZELDANODENSETSU", Shadow's Fall)
  zelda.shadow = !memcmp(rom.data() + 0x7fc0, "The Shadow's Fall", 17);
  zelda.cart = zelda.shadow
            || !memcmp(rom.data() + 0x7fc0, "THE LEGEND OF ZELDA", 19)
            || !memcmp(rom.data() + 0x7fc0, "ZELDANODENSETSU", 15);
  zelda.redux = zelda.cart && !zelda.shadow && rom.data()[0x7fde] == 0x9e && rom.data()[0x7fdf] == 0x9b;
  if(zelda.shadow) zelda.tileBase = 0x1e8000;
  else if(zelda.cart && rom.size() >= 0x1f0000
       && memcmp(rom.data() + 0x78000, "\x31\x70\x30\x70", 4)
       && !memcmp(rom.data() + 0x1e8000, "\x31\x70\x30\x70", 4)) {
    zelda.tileBase = 0x1e8000;
  }
}

auto PPU::zeldaFrame() -> void {
  zelda.on[0] = zelda.on[1] = zelda.crossing = false;
  zelda.indoors = zelda.verticalIndoor = zelda.doorHold = zelda.lampCone = false;
  if(!zelda.cart) return;
  if(!smw.cart) for(uint y : range(240)) smw.maskL[y] = -4096, smw.maskR[y] = 4096;
  if(wsExt <= 0) { zelda.oldLeft = -1; zelda.doorSnapshot = false; return; }
  auto r16 = [&](uint a) -> uint { return cpu.wram[a] | cpu.wram[a + 1] << 8; };

  uint8 rawModule = cpu.wram[0x10], rawSub = cpu.wram[0x11];
  // The dungeon map screen ($0E/$03 while $0200 is 1..6) erases the room tilemap for a 256px UI.
  if(rawModule == 0x0e && rawSub == 0x03 && cpu.wram[0x0200] >= 1 && cpu.wram[0x0200] <= 6) {
    if(!smw.cart && io.bgMode == 1) for(uint y : range(240)) smw.maskL[y] = 0, smw.maskR[y] = 256;
    return;
  }
  //(while a message or the menu is open the game is in its messaging mode, $0E, and keeps the mode it
  //came from in $010C/$010D: the room or area is still on screen and is treated as before)
  zelda.module = rawModule, zelda.submodule = rawSub;
  if(zelda.module == 0x0e) zelda.module = cpu.wram[0x010c], zelda.submodule = cpu.wram[0x010d];

  //(naming the player, Mode 1 attract story panels, Game Over menu, Triforce chamber, or THE END)
  if(!smw.cart && (zelda.module == 0x04
  || (zelda.module == 0x14 && io.bgMode == 1)
  || (zelda.module == 0x12 && zelda.submodule >= 5 && io.bgMode == 1)
  || (zelda.module == 0x19 && r16(0xa0) == 0x0189 && io.bgMode == 1)
  || (zelda.module == 0x1a && zelda.submodule >= 32 && io.bgMode == 1))) {
    for(uint y : range(240)) smw.maskL[y] = 0, smw.maskR[y] = 256;
    return;
  }

  // Overworld pits (module 0x11) use the falling sequence on both sides of the fade:
  // keep the validated outdoor map until $1B switches to the indoor target room.
  bool falling = zelda.module == 0x11;
  bool outdoors = zelda.module == 0x09 || zelda.module == 0x0b || zelda.module == 0x10
               || (falling && !cpu.wram[0x1b])
               || (zelda.module == 0x0f && !cpu.wram[0x1b])
               || (zelda.module == 0x12 && !cpu.wram[0x1b])
               || (zelda.module == 0x15 && !cpu.wram[0x1b])
               || (zelda.module == 0x18 && !cpu.wram[0x1b] && r16(0xe2) <= r16(0x0606))
               || (zelda.module == 0x1a && zelda.submodule < 32 && !cpu.wram[0x1b]);
  if(!outdoors || ((zelda.module == 0x09 || zelda.module == 0x0b) && !zelda.submodule)) zelda.oldLeft = -1;
  bool leaving = zelda.module == 0x0f && cpu.wram[0x1b];

  // Landing in Ganon's room (0x00) from the pyramid pit, or any pit landing frame before NMI syncs
  // BG2HOFS to $E2: show the native picture so stale outdoor scroll never mis-sizes the room (B8).
  // Likewise Agahnim 2's room during module 0x18 while indoors or while camera $E2 > area $0606 (B8).
  if(!smw.cart && ((falling && cpu.wram[0x1b] && (r16(0xa0) == 0x00 || io.bg2.hoffset != r16(0xe2)))
  || (zelda.module == 0x18 && (cpu.wram[0x1b] || r16(0xe2) > r16(0x0606))))) {
    for(uint y : range(240)) smw.maskL[y] = 0, smw.maskR[y] = 256;
    return;
  }

  if(zelda.module == 0x07 || leaving
  || (falling && cpu.wram[0x1b])
  || zelda.module == 0x13 || zelda.module == 0x16
  || (zelda.module == 0x12 && cpu.wram[0x1b])
  || (zelda.module == 0x15 && cpu.wram[0x1b])
  || (zelda.module == 0x19 && cpu.wram[0x1b])
  || (zelda.module == 0x1a && zelda.submodule < 32 && cpu.wram[0x1b])) {
    return zeldaIndoors();
  }
  zelda.room = -1;
  zelda.roomSteady = zelda.doorSnapshot = false;
  zelda.indoorLeft = zelda.indoorRight = 0;
  if(!outdoors) return;
  if(io.bgMode != 1) return;

  //the area: the camera limits are its edges (the picture is 256x224)
  int top = r16(0x0600), bottom = r16(0x0602), left = r16(0x0604), right = r16(0x0606);
  if(right < left || bottom < top) return;
  int areaW = right - left + 256 > 512 ? 1024 : 512;
  int areaH = bottom - top + 224 > 512 ? 1024 : 512;
  if(left & 511 || top & 511) return;

  // A new area replaces the old map in WRAM at scroll step 3 (submodule 3, or 17 in Lost Woods
  // mosaic scrolls 15..22), while $0600..$0606 keep the departing bounds until step 7.
  // $0708..$070E already hold the arriving area's base and size masks from step 1 onward.
  auto& layer = io.bg2;
  int scrollStep = zelda.module == 0x09
                 ? (zelda.submodule >= 1 && zelda.submodule <= 8 ? (int)zelda.submodule
                  : zelda.submodule >= 15 && zelda.submodule <= 22 ? (int)zelda.submodule - 14 : 0)
                 : 0;
  bool scrolling = scrollStep >= 1 && scrollStep <= 8;
  if(scrolling && !smw.cart && layer.screenSize == 3 && !layer.tileSize) {
    int sx = layer.hoffset, sy = layer.voffset;
    int direction = cpu.wram[0x0410];
    int maskY = r16(0x070a), maskX = r16(0x070e) << 3;
    int newTop = r16(0x0708), newLeft = r16(0x070c) << 3;
    int newH = maskY == 0x3f0 ? 1024 : maskY == 0x1f0 ? 512 : 0;
    int newW = maskX == 0x3f0 ? 1024 : maskX == 0x1f0 ? 512 : 0;
    bool validNew = newW && newH && !(newLeft & 511) && !(newTop & 511)
                 && newLeft >= 0 && newLeft <= 4096 - newW && newTop >= 0 && newTop <= 4096 - newH;

    if(zelda.oldLeft >= 0 && validNew && (direction == 4 || direction == 8)
    && left == zelda.oldLeft && top == zelda.oldTop) {
      bool adj = direction == 8 ? (newTop + newH == zelda.oldTop) : (newTop == zelda.oldTop + zelda.oldHeight);
      int commonL = max(zelda.oldLeft, newLeft), commonR = min(zelda.oldLeft + zelda.oldWidth, newLeft + newW);
      int seamY = direction == 8 ? zelda.oldTop : newTop;
      if(adj && commonR - commonL >= 256 && sx >= commonL && sx + 256 <= commonR
      && sy >= seamY - 226 && sy <= seamY) {
        zelda.left = newLeft, zelda.top = newTop;
        zelda.width = newW, zelda.height = newH;
        zelda.scrollX[1] = sx, zelda.scrollY[1] = sy;
        zelda.on[1] = zelda.crossing = true;
        int upperL = (direction == 8 ? newLeft : zelda.oldLeft) - sx;
        int upperR = (direction == 8 ? newLeft + newW : zelda.oldLeft + zelda.oldWidth) - sx;
        int lowerL = (direction == 8 ? zelda.oldLeft : newLeft) - sx;
        int lowerR = (direction == 8 ? zelda.oldLeft + zelda.oldWidth : newLeft + newW) - sx;
        for(uint y : range(240)) {
          bool upper = sy + (int)y < seamY;
          smw.maskL[y] = upper ? upperL : lowerL;
          smw.maskR[y] = upper ? upperR : lowerR;
        }
        return;
      }
    }

    if(zelda.oldLeft >= 0 && validNew && (direction == 1 || direction == 2)
    && (left == zelda.oldLeft || left == newLeft)) {
      bool adj = direction == 1 ? (newLeft == zelda.oldLeft + zelda.oldWidth) : (newLeft + newW == zelda.oldLeft);
      int commonT = max(zelda.oldTop, newTop), commonB = min(zelda.oldTop + zelda.oldHeight, newTop + newH);
      int seamX = direction == 1 ? newLeft : zelda.oldLeft;
      int t = direction == 1 ? sx - (seamX - 256) : seamX - sx;
      if(adj && commonB - commonT >= 224 && sy >= commonT && sy + 216 <= commonB && t >= 0 && t <= 256) {
        int winL = direction == 1 ? (seamX - zelda.oldWidth) + (zelda.oldWidth * t) / 256
                                  : seamX - (newW * t) / 256;
        int winR = direction == 1 ? seamX + (newW * t) / 256
                                  : (seamX + zelda.oldWidth) - (zelda.oldWidth * t) / 256;
        zelda.left = newLeft, zelda.top = newTop;
        zelda.width = newW, zelda.height = newH;
        zelda.scrollX[1] = sx, zelda.scrollY[1] = sy;
        zelda.crossing = zelda.on[1] = true;
        for(uint y : range(240)) {
          int wy = sy + (int)y, l = winL, r = winR;
          if(wy < newTop || wy >= newTop + newH) {
            if(direction == 1) r = min(r, seamX); else l = max(l, seamX);
          }
          if(wy < zelda.oldTop || wy >= zelda.oldTop + zelda.oldHeight) {
            if(direction == 1) l = max(l, seamX); else r = min(r, seamX);
          }
          smw.maskL[y] = l - sx, smw.maskR[y] = r - sx;
        }
        return;
      }
    }

    // Legacy saves loaded mid-scroll have no departing map: bound to a single 512px hardware span.
    if(zelda.oldLeft < 0 && scrollStep >= 2 && scrollStep <= 6 && validNew) {
      if(direction == 1 || direction == 2) {
        int edge = sx - left - (direction == 1 ? areaW : 0) + (areaW - 512);
        if(direction == 2) edge = sx - left;
        if(edge >= -256 && edge <= 0) {
          for(uint y : range(240)) smw.maskL[y] = edge, smw.maskR[y] = edge + 512;
          return;
        }
      } else if(direction == 4 || direction == 8) {
        int commonL = max(left, newLeft), commonR = min(left + areaW, newLeft + newW);
        if(commonR > commonL && sx >= commonL && sx + 256 <= commonR) {
          int spanR = min(commonR, sx + 512), spanL = max(commonL, spanR - 512);
          for(uint y : range(240)) smw.maskL[y] = spanL - sx, smw.maskR[y] = spanR - sx;
          return;
        }
      }
    }
  }

  const uint8_t* rom = cartridge.rom.data();
  auto blockTile = [&](uint wramBase, int wx, int wy) -> int {
    int rx = wx - left, ry = wy - top;
    if(rx < 0 || ry < 0 || rx >= areaW || ry >= areaH) return -1;
    uint block = r16(wramBase + ((ry >> 4) * 64 + (rx >> 4)) * 2);
    uint a = zelda.tileBase + (block & 0x1fff) * 8 + ((rx >> 3) & 1) * 2 + ((ry >> 3) & 1) * 4;
    if(a + 1 >= cartridge.rom.size()) return -1;
    return rom[a] | rom[a + 1] << 8;
  };

  IO::Background* layers[2] = {&io.bg1, &io.bg2};
  const uint wramBase[2] = {0x4000, 0x2000};
  for(uint n : range(2)) {
    auto& bg = *layers[n];
    if(bg.tileMode == TileMode::Inactive || bg.tileSize || bg.screenSize != 3) continue;
    //the game writes the whole world position to the scroll registers (its own copy in work RAM may
    //already be the next frame's)
    int sx = bg.hoffset, sy = bg.voffset;
    if(sx + 256 <= left || sx >= left + areaW || sy + 224 <= top || sy >= top + areaH) continue;
    //rebuild the original picture from the area data and compare it with video memory
    uint checked = 0, wrong = 0;
    for(int ty = 0; ty < 224; ty += 8) {
      auto& row = zelda.rows[ty / 8];
      const int rx = sx - left, ry = sy + ty - top;
      bool cache = n == 1 && rx >= 0 && rx + 256 <= areaW && ry >= 0 && ry < areaH;
      bool reuse = false;
      if(cache) {
        int phase = (rx & 8) | ((ry & 8) >> 1);
        int bytes = (rx & 8) ? 34 : 32;
        auto blocks = &cpu.wram[0x2000 + (ry >> 4) * 128 + (rx >> 4) * 2];
        reuse = row.phase == phase && !memcmp(row.blocks, blocks, bytes);
        if(!reuse) {
          row.phase = phase;
          memcpy(row.blocks, blocks, bytes);
        }
      }
      for(int tx = 0; tx < 256; tx += 8) {
        int wx = sx + tx, wy = sy + ty;
        int expect = reuse ? row.words[tx / 8] : blockTile(wramBase[n], wx, wy);
        if(expect < 0) { if(cache) row.phase = -1; continue; }
        if(cache && !reuse) row.words[tx / 8] = expect;
        uint mx = (wx >> 3) & 63, my = (wy >> 3) & 63;
        uint address = bg.screenAddress + (mx & 32 ? 1024 : 0) + (my & 32 ? 2048 : 0) + (my & 31) * 32 + (mx & 31);
        checked++;
        if(vram[address & 0x7fff] != (uint16)expect) wrong++;
      }
    }
    //(a few may differ for a frame while the game changes the area, e.g. a bush being cut)
    if(checked < 512 || wrong * 64 > checked) continue;
    zelda.on[n] = true;
    zelda.scrollX[n] = sx, zelda.scrollY[n] = sy;
  }
  zelda.left = left, zelda.top = top, zelda.width = areaW, zelda.height = areaH;
  //beyond the left and right edges of the area there is nothing: black, like outside the picture
  //(the main layer, BG2, sets where the area is on screen)
  if(zelda.on[1] && !smw.cart) {
    // Snapshot once, after validation and before the game changes maps.
    if(scrolling && scrollStep == 1 && zelda.oldLeft < 0) {
      memcpy(zelda.outgoing, &cpu.wram[0x2000], (areaH / 16) * 128);
      zelda.oldLeft = left;
      zelda.oldTop = top;
      zelda.oldWidth = areaW;
      zelda.oldHeight = areaH;
    }
    int l = left - zelda.scrollX[1], r = left + areaW - zelda.scrollX[1];
    for(uint y : range(240)) smw.maskL[y] = l, smw.maskR[y] = r;
  }
}

//indoors (houses, caves, dungeons) the background maps are 512x512 pixels and hold the whole room
//(a 512x512 area of the dungeon, in quadrants of 256x256), so beyond the room the side areas only
//repeat it. a room that is one quadrant wide ($A6 = 0) is shown with the camera locked sideways, and
//the map's other quadrant holds a copy of its layout that is never on screen. the side areas are left
//black beyond the room: for a one quadrant wide room, beyond the picture itself
auto PPU::zeldaIndoors() -> void {
  auto r16 = [&](uint a) -> uint { return cpu.wram[a] | cpu.wram[a + 1] << 8; };
  if(io.bgMode != 1 || io.bg2.screenSize != 3 || io.bg2.tileSize) {
    zelda.room = -1;
    zelda.roomSteady = zelda.doorSnapshot = false;
    return;
  }
  int sx = io.bg2.hoffset, sy = io.bg2.voffset;
  int shakeX = (int16_t)r16(0x011a);
  int baseSx = ((uint16_t)(r16(0xe2) + shakeX) == (uint16_t)sx && abs(shakeX) <= 16) ? (int)r16(0xe2) : sx;
  int room = r16(0xa0);

  if(cpu.wram[0x0458] && !(zelda.module == 0x07 && zelda.submodule == 0x14)) {
    zelda.lampCone = true;
    int lx = ((int)r16(0x22) - baseSx) & 511, ly = ((int)r16(0x20) - sy) & 511;
    zelda.lampGx = lx > 384 ? lx - 512 : lx;
    zelda.lampGy = ly > 384 ? ly - 512 : ly;
  }

  // Shadow's Fall starting house extends 16 pixels left of the native picture; next copy begins at x=496.
  if(zelda.shadow && room == 0x0104 && baseSx == 0x900) {
    zelda.room = room, zelda.roomScrollX = baseSx, zelda.roomMoved = false, zelda.roomSteady = true;
    zelda.indoorLeft = baseSx - 16, zelda.indoorRight = baseSx + 256, zelda.indoorHalf = true;
    zelda.indoors = true;
    if(!smw.cart) for(uint y : range(240)) smw.maskL[y] = baseSx - 16 - sx, smw.maskR[y] = baseSx + 256 - sx;
    return;
  }

  bool steady = zelda.module == 0x07 && zelda.submodule == 0x00 && !io.displayDisable;
  if(room != zelda.room || !zelda.roomSteady) {
    zelda.room = room;
    zelda.roomScrollX = baseSx;
    zelda.roomMoved = false;
  } else if(steady && baseSx != zelda.roomScrollX) {
    zelda.roomMoved = true;
  }
  zelda.roomSteady = steady;

  // Inter-supertile room scroll (module 0x07, submodule 0x02): $0418 is 0=Up, 1=Down, 2=Right, 3=Left,
  // and $B0 is sub-state 0..15 (new room's first half uploads at 4..6, scrolls at 8, second half at 9..11).
  if(zelda.module == 0x07 && zelda.submodule == 0x02) {
    uint8 dir = cpu.wram[0x0418], step = cpu.wram[0xb0];
    if(dir < 2) {
      int seamY = (sy + 256) & ~511;
      bool arrHalf = step < 3 ? zelda.indoorHalf : (cpu.wram[0xa6] == 0 && !(baseSx & 255));
      int arrL = arrHalf ? baseSx : baseSx & ~511, arrR = arrL + (arrHalf ? 256 : 512);
      int depL = zelda.indoorRight > zelda.indoorLeft ? zelda.indoorLeft : arrL;
      int depR = zelda.indoorRight > zelda.indoorLeft ? zelda.indoorRight : arrR;
      if(!arrHalf && baseSx + 256 > arrR) return;
      zelda.indoors = true;
      zelda.verticalIndoor = (depL != arrL || depR != arrR);
      zelda.indoorSeamY = seamY;
      if(step >= 12) zelda.indoorLeft = arrL, zelda.indoorRight = arrR, zelda.indoorHalf = arrHalf;
      if(!smw.cart) {
        for(uint y : range(240)) {
          bool arriving = dir == 1 ? (sy + (int)y >= seamY) : (sy + (int)y < seamY);
          smw.maskL[y] = (arriving ? arrL : depL) - sx;
          smw.maskR[y] = (arriving ? arrR : depR) - sx;
        }
      }
      return;
    } else if(dir <= 3) {
      int seamX = (baseSx + 256) & ~511;
      if(step < 4) {
        if(!smw.cart && !zelda.doorSnapshot && zelda.indoorRight > zelda.indoorLeft && !zelda.indoorHalf) {
          for(uint i : range(4096)) {
            smw.wide[0][i] = vram[(io.bg1.screenAddress + i) & 0x7fff];
            smw.wide[1][i] = vram[(io.bg2.screenAddress + i) & 0x7fff];
          }
          zelda.doorSnapshot = true;
        }
        int depL = zelda.indoorRight > zelda.indoorLeft ? zelda.indoorLeft : sx;
        int depR = zelda.indoorRight > zelda.indoorLeft ? zelda.indoorRight : sx + 256;
        zelda.indoors = true;
        if(!smw.cart) for(uint y : range(240)) smw.maskL[y] = depL - sx, smw.maskR[y] = depR - sx;
        return;
      }
      if(step < 12) {
        zelda.indoors = true;
        if(!zelda.indoorHalf && zelda.doorSnapshot) {
          int t = max(0, min(256, dir == 2 ? baseSx - (seamX - 256) : seamX - baseSx));
          int worldL = dir == 2 ? (seamX - 512) + 2 * t : seamX - t;
          int worldR = dir == 2 ? seamX + t : (seamX + 512) - 2 * t;
          zelda.doorHold = t < 128;
          zelda.doorSeamX = seamX;
          zelda.doorDir = dir;
          if(!smw.cart) for(uint y : range(240)) smw.maskL[y] = worldL - sx, smw.maskR[y] = worldR - sx;
        } else {
          if(!smw.cart) for(uint y : range(240)) smw.maskL[y] = 0, smw.maskR[y] = 256;
        }
        return;
      }
      zelda.doorSnapshot = false;
    }
  } else {
    zelda.doorSnapshot = false;
  }

  // Intra-room horizontal scroll between two 1-quadrant ($A6 = 0) sub-rooms stays 256px wide throughout.
  if(zelda.module == 0x07 && zelda.submodule == 0x01 && cpu.wram[0xa6] == 0 && cpu.wram[0x0418] >= 2) {
    zelda.indoors = true;
    zelda.indoorLeft = baseSx, zelda.indoorRight = baseSx + 256, zelda.indoorHalf = true;
    if(!smw.cart) for(uint y : range(240)) smw.maskL[y] = 0, smw.maskR[y] = 256;
    return;
  }

  if(zelda.module == 0x07 && zelda.submodule > 0x1a) return;
  bool half = cpu.wram[0xa6] == 0 && !zelda.roomMoved && !(baseSx & 255);
  int left = half ? baseSx : baseSx & ~511, right = left + (half ? 256 : 512);
  if(!half && baseSx + 256 > right) return;  //(the camera is not inside one room)
  zelda.indoors = true;
  zelda.indoorLeft = left, zelda.indoorRight = right, zelda.indoorHalf = half;
  if(smw.cart) return;
  for(uint y : range(240)) smw.maskL[y] = left - sx, smw.maskR[y] = right - sx;
}

//where the camera stops at the edge of an area or a room, one side area would be black beyond it. the
//view is moved sideways instead, so it ends at the edge and shows that much more on the other side
//(from the area data, or the room in video memory); an area or room narrower than the view is centred.
//as the camera moves away from the edge the view stands still until it is centred on the picture again.
//the status display (the third layer) stays where it is. when the edges change at once (entering or
//leaving, a scrolling transition) the view slides over, or changes while the screen is dark
auto PPU::zeldaPan() -> void {
  if(!zelda.cart || smw.cart) return;
  int ext = wsExt, target = 0;
  int l = smw.maskL[100], r = smw.maskR[100];
  auto offset = [&](int left, int right) -> int {
    int a = left + ext, b = 256 + ext - right;
    int delta = a + b > 0 ? (a - b) / 2 : a > 0 ? a : b > 0 ? -b : 0;
    return max(-ext, min(ext, delta));
  };
  bool vertical = zelda.crossing && zelda.top != zelda.oldTop;
  if(ext > 0 && wsPanOn() && l > -2048 && r < 2048 && r > l) {
    target = offset(l, r);
    // Interpolate over the visible part of each map. Derive the camera
    // from scroll position so a load at another width needs no catch-up.
    if(vertical && ext <= 128) {
      // When both areas can fill the view, align to their common horizontal overlap.
      int commonL = max(zelda.left, zelda.oldLeft) - zelda.scrollX[1];
      int commonR = min(zelda.left + zelda.width, zelda.oldLeft + zelda.oldWidth) - zelda.scrollX[1];
      target = offset(commonL, commonR);
    } else if(vertical) {
      int split = max(0, min(224, max(zelda.top, zelda.oldTop) - zelda.scrollY[1]));
      int upper = offset(smw.maskL[0], smw.maskR[0]);
      int lower = offset(smw.maskL[223], smw.maskR[223]);
      target = (upper * split + lower * (224 - split)) / 224;
    } else if(zelda.verticalIndoor) {
      int split = max(0, min(224, zelda.indoorSeamY - (int)io.bg2.voffset));
      int upper = offset(smw.maskL[0], smw.maskR[0]);
      int lower = offset(smw.maskL[223], smw.maskR[223]);
      target = (upper * split + lower * (224 - split)) / 224;
    }
  }
  bool initial = zelda.firstPan && zelda.on[1];
  zelda.firstPan = false;
  // Dungeon stairs, floor falls, and warp pads fade BG palettes cgram[32..127] to black while keeping
  // INIDISP=15 for the HUD; snap pan invisibly while the playfield palettes are all black.
  bool bgPaletteDark = false;
  if(zelda.indoors && zelda.module == 0x07
  && (zelda.submodule == 0x06 || zelda.submodule == 0x07 || zelda.submodule == 0x0e || zelda.submodule == 0x15)) {
    bgPaletteDark = true;
    for(uint i = 32; i < 128 && bgPaletteDark; i++) bgPaletteDark = cgram[i] == 0;
  }
  // (with the wide option turned off there is no side area: no slide back)
  if(ext <= 0 || initial || (zelda.crossing && (!vertical || zelda.submodule >= 4))
  || io.displayDisable || io.displayBrightness == 0 || bgPaletteDark) {
    zelda.pan = target;
  } else {
    zelda.pan += max(-8, min(8, target - zelda.pan));
  }
  // Never let a shrinking single-span mask clip into the unpanned 256px HUD/center while pan catches up.
  if(ext > 0 && !vertical && !zelda.verticalIndoor && l > -2048 && r < 2048 && l <= 0 && r >= 256) {
    zelda.pan = max(l, min(r - 256, zelda.pan));
  }
  if(zelda.pan && l > -2048) for(uint y : range(240)) smw.maskL[y] -= zelda.pan, smw.maskR[y] -= zelda.pan;
}

//the tilemap word for a tile in the side areas: -1 = nothing there (beyond the edges of the area)
auto PPU::zeldaTile(uint n, int x, int y) const -> int {
  int wx = zelda.scrollX[n] + x, wy = zelda.scrollY[n] + y;
  int rx = wx - zelda.left, ry = wy - zelda.top;
  bool prior = zelda.crossing && n == 1 && wx >= zelda.oldLeft && wx < zelda.oldLeft + zelda.oldWidth
            && wy >= zelda.oldTop && wy < zelda.oldTop + zelda.oldHeight;
  if(prior) {
    rx = wx - zelda.oldLeft;
    ry = wy - zelda.oldTop;
  } else if(rx < 0 || ry < 0 || rx >= zelda.width || ry >= zelda.height) return -1;
  const uint wramBase = n == 0 ? 0x4000 : 0x2000;
  uint a = wramBase + ((ry >> 4) * 64 + (rx >> 4)) * 2;
  uint block = prior ? zelda.outgoing[a - 0x2000] | zelda.outgoing[a - 0x2000 + 1] << 8
                     : cpu.wram[a] | cpu.wram[a + 1] << 8;
  uint r = zelda.tileBase + (block & 0x1fff) * 8 + ((rx >> 3) & 1) * 2 + ((ry >> 3) & 1) * 4;
  if(r + 1 >= cartridge.rom.size()) return -1;
  return cartridge.rom.data()[r] | cartridge.rom.data()[r + 1] << 8;
}
