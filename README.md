# Cs-walls

Compile it as an x64 DLL with MinHook and ImGui (DX11 backend).

Inject the DLL into the internal CS:GO 2 process using a tested injector that works on 64-bit.

In DllMain, the DLL starts a thread that:

Gets the Present address from a temporary SwapChain.

Hooks Present via MinHook.

Renders ImGui and boxes around enemies inside the Present hook.

Launch the game and enter a match — you'll see basic boxes and text with enemy coordinates. 
