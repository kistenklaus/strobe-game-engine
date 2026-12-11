struct PushConstants {
  uint bufferIndex;
}

[[vk::push_constant]]
PushConstants pc;

[shader("compute")]
[numthreads(1, 1, 1)]
void main() {
  RWStructuredBuffer<uint> values = ResourceDescriptorHeap[pc.bufferIndex];
  values[0] += 1;
}
