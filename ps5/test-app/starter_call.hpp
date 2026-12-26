// Calls of the console's libkernel from an app that was put into our starter.
//
// The system doesn't know the app's code: it is in none of the process's modules. In the starter's process, unlike FAKE00000's, libkernel's
// pthread_setspecific asks which module its caller is in and then reads that module's data without looking whether there is one. So the
// call has to come back into a module first. There it finds the return instruction that rb_read_note names, and is with us at once.
// Everything in the app that has data for each thread needs this function: SDL, thread_local, C++ exceptions, std::thread, curl. The app is
// linked with --wrap=pthread_setspecific.
#pragma once
#include <cstdint>

extern "C" {
// function(first, second), which returns through the return instruction at this address.
int rb_call_through(int (*function)(unsigned, const void*), unsigned first, const void* second, uint64_t returnAt);
int __wrap_pthread_setspecific(unsigned key, const void* value);
}

namespace rb::ps5 {

// Before the first thread, and before the first use of the above. 0, as at the start: the function is called as usual.
void set_starter_return(uint64_t address);

}  // namespace rb::ps5
