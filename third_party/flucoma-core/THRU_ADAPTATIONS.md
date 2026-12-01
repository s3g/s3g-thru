FluCoMa core revision 2770434b8e93acfa4fc798367ba67184fd8146c8.
Source: https://github.com/flucoma/flucoma-core
Selected unmodified algorithms: MelBands, DCT, SpectralShape and support headers.
FluidMemory.hpp uses Thru’s ordinary std::allocator adapter instead of foonathan memory.
This adapter is restricted to the offline file worker; it is not a real-time allocator.
Eigen 3.4.0 is compiled with EIGEN_MPL2_ONLY. No Spectra or HISSTools code is used.
