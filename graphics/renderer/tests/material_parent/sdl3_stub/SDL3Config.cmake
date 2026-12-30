# Spec: material-build. Behaviour changes go through it.
# Stands in for SDL3 in material_parent's project, which builds no code, so configuring ngen neither fetches nor
# builds SDL.
add_library(SDL3::SDL3 INTERFACE IMPORTED)
