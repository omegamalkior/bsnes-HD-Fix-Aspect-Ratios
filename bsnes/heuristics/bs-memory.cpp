namespace Heuristics {

struct BSMemory {
  BSMemory(vector<uint8_t>& data, string location);
  explicit operator bool() const;
  auto manifest() const -> string;

private:
  vector<uint8_t>& data;
  string location;
  bool isROM = false;
};

BSMemory::BSMemory(vector<uint8_t>& data, string location) : data(data), location(location) {
  if((data.size() & 0x7fff) == 512) {
    memory::move(&data[0], &data[512], data.size() - 512);
    data.resize(data.size() - 512);
  }
  if(data.size() < 0x8000) return;

  uint32_t alloc = 0;
  bool foundHeader = false;
  for(uint off : {0x7fb0u, 0xffb0u}) {
    if(data.size() < off + 0x30) continue;
    if(data[off + 0x2a] != 0x33) continue;
    uint16_t comp = data[off + 0x2c] | data[off + 0x2d] << 8;
    uint16_t csum = data[off + 0x2e] | data[off + 0x2f] << 8;
    if(((comp + csum) & 0xffff) != 0xffff) continue;
    alloc = data[off + 0x20] | data[off + 0x21] << 8 | data[off + 0x22] << 16 | data[off + 0x23] << 24;
    if(alloc == 0 && data[off + 0x29] == 0x00) isROM = true;
    foundHeader = true;
    break;
  }

  if(!isROM && data.size() > 0x400000) {
    isROM = true;
  }

  if(!isROM) {
    uint targetSize = data.size() <= 0x100000 ? 0x100000 : data.size() <= 0x200000 ? 0x200000 : 0x400000;
    if(data.size() < targetSize) {
      uint origSize = data.size();
      uint baseOffset = 0;
      if(foundHeader && targetSize == 0x100000 && (alloc & 0xff) && alloc != 0xffffffffu) {
        uint firstBlock = 0;
        while(!(alloc >> firstBlock & 1)) firstBlock++;
        if(firstBlock * 0x20000 + origSize <= targetSize) baseOffset = firstBlock * 0x20000;
      }
      data.resize(targetSize);
      if(baseOffset) {
        memory::move(&data[baseOffset], &data[0], origSize);
        memory::fill<uint8_t>(&data[0], baseOffset, 0xff);
      }
      if(baseOffset + origSize < targetSize) {
        memory::fill<uint8_t>(&data[baseOffset + origSize], targetSize - (baseOffset + origSize), 0xff);
      }
    }
  }
}

BSMemory::operator bool() const {
  return data.size() >= 0x8000;
}

auto BSMemory::manifest() const -> string {
  if(!operator bool()) return {};

  string output;
  output.append("game\n");
  output.append("  sha256: ", Hash::SHA256(data).digest(), "\n");
  output.append("  label:  ", Location::prefix(location), "\n");
  output.append("  name:   ", Location::prefix(location), "\n");
  output.append("  board\n");
  output.append(Memory{}.type(isROM ? "ROM" : "Flash").size(data.size()).content("Program").text());
  return output;
}

}
