#pragma once
#include <d3d11.h>

#include "textures.h"

namespace snowmap::textures {
void on_create(const D3D11_TEXTURE2D_DESC* desc, ID3D11Texture2D* tex);
void update(ID3D11Device* dev, ID3D11DeviceContext* ctx);
}  // namespace snowmap::textures
