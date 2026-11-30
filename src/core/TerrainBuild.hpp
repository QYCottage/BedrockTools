#pragma once

#include <bedrocktools/sdk/client/ClientInstance.hpp>

namespace bedrocktools::core::terrain {

struct Build {
    sdk::RenderChunkBuilder* builder;
    const sdk::RenderChunkGeometry* geometry;
};

bool install();
const Build* current();
bool invalidateAll(sdk::ClientInstance* client);

}
