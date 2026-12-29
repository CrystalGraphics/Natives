rootProject.name = "natives"

include("loader")
include("desktop")
include("avif")

// The project keeps the name its artifact and its users know
include("freetype-msdfgen-harfbuzz-bindings")
project(":freetype-msdfgen-harfbuzz-bindings").projectDir = file("fonts")
