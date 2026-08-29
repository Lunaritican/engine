file(REMOVE_RECURSE
  "libroblox.pdb"
  "libroblox.so"
  "libroblox.so.manifest"
)

# Per-language clean rules from dependency scanning.
foreach(lang C CXX)
  include(CMakeFiles/roblox.dir/cmake_clean_${lang}.cmake OPTIONAL)
endforeach()
