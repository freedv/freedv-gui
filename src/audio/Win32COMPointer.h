//=========================================================================
// Name:            Win32COMPointer.h
// Purpose:         Smart pointer for COM objects.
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

#ifndef WIN32_COM_POINTER_H
#define WIN32_COM_POINTER_H

#include <cstddef>
#include <utility>

// Owns one reference to a COM object (anything with AddRef() and Release()),
// releasing it when it's replaced or destroyed. Interface is the COM
// interface pointed to, e.g. ComPtr<IMMDevice>.
template <typename Interface>
class ComPtr
{
public:
    ComPtr() noexcept = default;
    ComPtr(std::nullptr_t) noexcept {}

    ComPtr(const ComPtr& other) noexcept
        : ptr_(other.ptr_)
    {
        addRef_();
    }

    ComPtr(ComPtr&& other) noexcept
        : ptr_(std::exchange(other.ptr_, nullptr))
    {
    }

    // From a pointer to a derived interface.
    template <typename Other>
    ComPtr(const ComPtr<Other>& other) noexcept
        : ptr_(other.Get())
    {
        addRef_();
    }

    ~ComPtr() noexcept
    {
        Reset();
    }

    // (By value: copies and moves, and nullptr, all come through here.)
    ComPtr& operator=(ComPtr other) noexcept
    {
        Swap(other);
        return *this;
    }

    Interface* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    Interface* Get() const noexcept { return ptr_; }

    // For a COM call's out parameter (e.g. IMMDeviceEnumerator::GetDevice):
    // drops the object held, if any, so the call can store its own.
    Interface** GetAddressOf() noexcept
    {
        Reset();
        return &ptr_;
    }

    // Drops the object held, if any.
    void Reset() noexcept
    {
        if (Interface* ptr = std::exchange(ptr_, nullptr))
        {
            ptr->Release();
        }
    }

    // Takes over a reference the caller already holds.
    void Attach(Interface* ptr) noexcept
    {
        Reset();
        ptr_ = ptr;
    }

    // Gives the reference held to the caller, who must release it.
    Interface* Detach() noexcept
    {
        return std::exchange(ptr_, nullptr);
    }

    void Swap(ComPtr& other) noexcept
    {
        std::swap(ptr_, other.ptr_);
    }

    // Asks the object for another of its interfaces (QueryInterface()):
    // empty if it doesn't have it.
    template <typename Other>
    ComPtr<Other> As() const noexcept
    {
        ComPtr<Other> result;
        if (ptr_ != nullptr)
        {
            // (The Windows SDK's IUnknown::QueryInterface(Q**) overload.)
            ptr_->QueryInterface(result.GetAddressOf());
        }
        return result;
    }

private:
    Interface* ptr_ = nullptr;

    void addRef_() const noexcept
    {
        if (ptr_ != nullptr)
        {
            ptr_->AddRef();
        }
    }
};

#endif // WIN32_COM_POINTER_H
