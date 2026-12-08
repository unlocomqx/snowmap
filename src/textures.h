#pragma once
#include <d3d11.h>

#include <cstdint>
#include <vector>

namespace snowmap::textures {

struct Info {
  int id;
  ID3D11ShaderResourceView* srv;
  UINT width, height, mips;
  DXGI_FORMAT format;
  uint64_t fingerprint;
  bool hashed;
  bool calibrated;
};

void on_create(const D3D11_TEXTURE2D_DESC* desc, ID3D11Texture2D* tex);
void update(ID3D11Device* dev, ID3D11DeviceContext* ctx);

std::vector<Info> list();
bool select(int id);
void unselect();
ID3D11ShaderResourceView* current(uint64_t* fingerprint = nullptr);
void shutdown();

}  // namespace snowmap::textures
