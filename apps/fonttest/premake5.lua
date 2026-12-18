project "fonttest"
   kind "ConsoleApp"

   language "C"
   cdialect "C99"

   includedirs { "../../", "../../demos/additions", "../../demos/dependencies" }

   files { "fonttest.c", "fonttest_fontloader.c", "fonttest.h" }

   filter "system:linux"
      links { "m", "dl", "pthread" }
