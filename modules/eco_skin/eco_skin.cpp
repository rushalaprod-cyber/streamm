#ifdef ECO_SKIN_H_INCLUDED
 /* When you add this cpp file to your project, you mustn't include it in a file where you've
    already included any other headers - just put it inside a file on its own, possibly with your config
    flags preceding it, but don't include anything else. That also includes avoiding any automatic prefix
    header files that the compiler may be using. */
 #error "Incorrect use of JUCE cpp file"
#endif

#include "eco_skin.h"

#if JUCE_MODULE_AVAILABLE_juce_audio_processors
 #include <juce_audio_processors/juce_audio_processors.h>
#endif

#include "source/eco_Skin.cpp"
