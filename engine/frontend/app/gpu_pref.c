// gpu_pref.c — ask the laptop's discrete GPU to run the game (Windows Optimus / PowerXpress).
//
// On machines with two GPUs the driver picks the power-saving one (usually Intel) unless the executable exports these
// symbols. Intel's OpenGL driver 31.0.101.2145 hangs / TDRs under this engine's match load, while the discrete GPU
// (NVIDIA MX110 here) does not; the discrete GPU is also the right default for a 3D game. No effect on single-GPU
// systems or non-Windows builds.
#if defined(_WIN32)
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001ul;   // NVIDIA
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;       // AMD
#endif
