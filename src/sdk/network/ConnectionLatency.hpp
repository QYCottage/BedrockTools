#pragma once

namespace bedrocktools::sdk::connectionLatency {

void initialize();
void setSampling(bool enabled);
int currentPing();

}
