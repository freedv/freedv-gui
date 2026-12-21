//=========================================================================
// Name:            ComPtrTest.cpp
// Purpose:         Unit tests for ComPtr (Win32COMPointer.h).
//
// Authors:         Mooneer Salem
// License:
//
//  All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions
// are met:
//
// - Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//
// - Redistributions in binary form must reproduce the above copyright
// notice, this list of conditions and the following disclaimer in the
// documentation and/or other materials provided with the distribution.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER
// OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
// EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
// PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
// LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
// NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
// SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
//
//=========================================================================

// Tests ComPtr's reference counting with a stand-in for a COM object, so it
// runs everywhere. (As() needs a real COM object, so it isn't tested here.)

#include <cstdio>
#include <utility>
#include "../Win32COMPointer.h"

namespace
{

struct FakeObject
{
    int refs = 1; // as a COM object comes from whatever created it
    unsigned long AddRef() { return ++refs; }
    unsigned long Release() { return --refs; }
};

bool passed = true;

void check(bool ok, const char* what)
{
    printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    passed &= ok;
}

} // namespace

int main()
{
    FakeObject a, b;
    {
        ComPtr<FakeObject> empty;
        ComPtr<FakeObject> fromNull = nullptr;
        check(!empty && !fromNull && empty.Get() == nullptr, "empty pointers");

        ComPtr<FakeObject> p;
        p.Attach(&a);
        check(p && p.Get() == &a && a.refs == 1, "Attach takes the caller's reference");

        {
            ComPtr<FakeObject> copy = p;
            check(a.refs == 2 && copy.Get() == &a, "copying adds a reference");
            ComPtr<FakeObject> moved = std::move(copy);
            check(a.refs == 2 && !copy && moved.Get() == &a, "moving doesn't");
        }
        check(a.refs == 1, "destruction releases");

        ComPtr<FakeObject> q;
        q.Attach(&b);
        q = p;
        check(a.refs == 2 && b.refs == 0 && q.Get() == &a, "assignment releases the old object");
        ComPtr<FakeObject>& sameQ = q;
        q = sameQ;
        check(a.refs == 2, "self-assignment");
        q = nullptr;
        check(a.refs == 1 && !q, "assigning nullptr releases");

        b.refs = 1;
        FakeObject** out = q.GetAddressOf();
        *out = &b; // as a COM call would
        check(q.Get() == &b && b.refs == 1, "GetAddressOf fills in an empty pointer");
        q.GetAddressOf();
        check(b.refs == 0 && !q, "GetAddressOf releases what was held");

        FakeObject* detached = p.Detach();
        check(detached == &a && !p && a.refs == 1, "Detach hands the reference over");
        p.Attach(detached);
        p.Reset();
        check(a.refs == 0 && !p, "Reset releases");
    }
    return passed ? 0 : 1;
}
