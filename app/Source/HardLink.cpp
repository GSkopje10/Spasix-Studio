// Windows hard links, in their own file so <windows.h> never meets the rest of SpasiX.
#ifdef _WIN32
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>

bool spasixHardLink (const wchar_t* target, const wchar_t* existing)
{
    return CreateHardLinkW (target, existing, nullptr) != 0;
}
#endif
