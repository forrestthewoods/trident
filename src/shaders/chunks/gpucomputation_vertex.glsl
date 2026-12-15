// GPUComputationRenderer's pass-through vertex shader (three.js examples/jsm/misc/GPUComputationRenderer.js).
// Use it as the @vertex body of every compute program: `#include <gpucomputation_vertex>`.
void main()	{

	gl_Position = vec4( position, 1.0 );

}
