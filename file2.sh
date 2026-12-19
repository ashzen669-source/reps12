# MSVC
cl /EHsc /O2 external_esp.cpp /link user32.lib gdi32.lib

# MinGW
g++ -O2 -o esp.exe external_esp.cpp -lgdi32 -luser32