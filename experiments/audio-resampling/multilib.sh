# Source from the checkout on an amd64 Ubuntu host with the i386 runtime
lib=$PWD/build/experiments/audio-resampling/multilib/usr
inc=$lib/include/x86_64-linux-gnu
sed -i "s| [^ ]*/lib32/libc_nonshared.a| $lib/lib32/libc_nonshared.a|" "$lib/lib32/libc.so"
ln -sfn /usr/lib32/libm.so.6 "$lib/lib32/libm.so"
export LIBRARY_PATH=$lib/lib/gcc/x86_64-linux-gnu/15/32:$lib/lib32:/usr/lib32
export CPLUS_INCLUDE_PATH=$inc/c++/15/32:$inc:/usr/include/x86_64-linux-gnu
