/*------------------------------------------------------------------------------
-- This file is a part of the SciQLop Software
-- Copyright (C) 2022, Plasma Physics Laboratory - CNRS
--
-- This program is free software; you can redistribute it and/or modify
-- it under the terms of the GNU General Public License as published by
-- the Free Software Foundation; either version 2 of the License, or
-- (at your option) any later version.
--
-- This program is distributed in the hope that it will be useful,
-- but WITHOUT ANY WARRANTY; without even the implied warranty of
-- MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
-- GNU General Public License for more details.
--
-- You should have received a copy of the GNU General Public License
-- along with this program; if not, write to the Free Software
-- Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA
-------------------------------------------------------------------------------*/
/*-- Author : Alexis Jeandet
-- Mail : alexis.jeandet@member.fsf.org
----------------------------------------------------------------------------*/

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <string_view>

#if defined(slots) && (defined(__GNUC__) || defined(_MSC_VER) || defined(__clang__))
#pragma push_macro("slots")
#undef slots
extern "C"
{
/*
 * Python 2 uses the "register" keyword, which is deprecated in C++ 11
 * and forbidden in C++17.
 */
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-register"
#endif

#include <Python.h>
#include <pybuffer.h>

#if defined(__clang__)
#pragma clang diagnostic pop
#endif
}
#else
extern "C"
{
#include <Python.h>
}
#endif

#ifdef _TRACE_REF_COUNT
#include <iostream>
#endif

#include <deque>
#include <mutex>
#include <variant>
#include <functional>
#include <QDebug>
#include <QThread>

#define SKIP_PYTHON_INTERFACE_CPP
#include "SciQLopPlots/Python/PythonInterface.hpp"

struct PyAutoScopedGIL
{
    PyGILState_STATE gstate;

    PyAutoScopedGIL() { gstate = PyGILState_Ensure(); }

    ~PyAutoScopedGIL() { PyGILState_Release(gstate); }
};

// The traceback of the Python error being raised, as text, for fetch_failed. The error is then
// printed through sys.excepthook, where applications log their errors, and cleared.
static std::string take_python_error()
{
    PyObject *type = nullptr, *value = nullptr, *tb = nullptr;
    PyErr_Fetch(&type, &value, &tb);
    PyErr_NormalizeException(&type, &value, &tb);
    std::string text = "unknown Python error";
    if (auto* traceback = PyImport_ImportModule("traceback"))
    {
        if (auto* lines = PyObject_CallMethod(traceback, "format_exception", "OOO", type ? type : Py_None,
                                              value ? value : Py_None, tb ? tb : Py_None))
        {
            if (auto* sep = PyUnicode_FromString(""))
            {
                if (auto* joined = PyUnicode_Join(sep, lines))
                {
                    Py_ssize_t n = 0;
                    if (const char* utf8 = PyUnicode_AsUTF8AndSize(joined, &n))
                        text.assign(utf8, static_cast<std::size_t>(n));
                    Py_DECREF(joined);
                }
                Py_DECREF(sep);
            }
            Py_DECREF(lines);
        }
        Py_DECREF(traceback);
    }
    PyErr_Clear();
    PyErr_Restore(type, value, tb);
    PyErr_Print();
    return text;
}

// ---------------------------------------------------------------------------
// Deferred Python object release queue
//
// When a PyObject ref-decrement (or PyBuffer_Release) would need to acquire
// the GIL on a thread that doesn't already hold it, we push the work to this
// queue instead of blocking.  The queue is drained whenever any thread already
// holds the GIL (in get_data(), _inc_ref, or init_buffer).
// ---------------------------------------------------------------------------

struct DeferredPyRelease
{
    // Either a PyObject* to Py_DECREF, or a Py_buffer to PyBuffer_Release
    // plus an optional PyObject* to also DECREF (the owner).
    enum class Kind { DecRef, BufferRelease };
    Kind kind;
    PyObject* obj = nullptr;       // for DecRef, or buffer owner
    Py_buffer buffer = { 0 };      // for BufferRelease
};

static std::mutex s_deferred_mutex;
static std::deque<DeferredPyRelease> s_deferred_queue;

// Must be called while GIL is held
static void _drain_deferred_queue()
{
    std::deque<DeferredPyRelease> local;
    {
        std::lock_guard<std::mutex> lk(s_deferred_mutex);
        local.swap(s_deferred_queue);
    }
    for (auto& item : local)
    {
        if (item.kind == DeferredPyRelease::Kind::DecRef)
        {
            Py_DECREF(item.obj);
        }
        else // BufferRelease
        {
            PyBuffer_Release(&item.buffer);
        }
    }
}

static void _drain_deferred_buffers_only()
{
    std::deque<DeferredPyRelease> local;
    {
        std::lock_guard<std::mutex> lk(s_deferred_mutex);
        local.swap(s_deferred_queue);
    }
    for (auto& item : local)
    {
        if (item.kind == DeferredPyRelease::Kind::BufferRelease)
            PyBuffer_Release(&item.buffer);
    }
}

static std::once_flag s_atexit_registered;
static void _ensure_atexit_drain()
{
    std::call_once(s_atexit_registered, []() {
        Py_AtExit([]() { _drain_deferred_buffers_only(); });
    });
}

static int _pending_call_drain(void*)
{
    _drain_deferred_queue();
    return 0;
}

// Py_AddPendingCall is documented as callable without holding the GIL. It
// wakes the main interpreter to run _pending_call_drain on its next bytecode
// dispatch, so the queue empties opportunistically instead of only when some
// thread next happens to call back into a PythonInterface entry point (which
// may never happen again if plotting goes idle, pinning large arrays).
// A full pending-call ring (return -1) just means the next enqueue retries.
static void _schedule_pending_drain()
{
    Py_AddPendingCall(&_pending_call_drain, nullptr);
}

static void _enqueue_decref(PyObject* obj)
{
    _ensure_atexit_drain();
    {
        std::lock_guard<std::mutex> lk(s_deferred_mutex);
        s_deferred_queue.push_back({ DeferredPyRelease::Kind::DecRef, obj, { 0 } });
    }
    _schedule_pending_drain();
}

static void _enqueue_buffer_release(Py_buffer buf)
{
    _ensure_atexit_drain();
    {
        std::lock_guard<std::mutex> lk(s_deferred_mutex);
        s_deferred_queue.push_back({ DeferredPyRelease::Kind::BufferRelease, nullptr, buf });
    }
    _schedule_pending_drain();
}

// The stable ABI (abi3) cannot tell whether this thread holds the GIL
// (PyGILState_Check is not part of it), so no helper below asks. An incref must
// happen now: PyGILState_Ensure is safe even on a thread already holding the GIL.
// Releases are queued instead and drained by a pending call on the main thread,
// so a thread never blocks waiting for the GIL just to drop a reference.
inline void _inc_ref(PyObject* obj)
{
#ifdef _TRACE_REF_COUNT
    std::cout << "Inc ref " << obj << " " << obj->ob_refcnt << std::endl;
#endif
    PyGILState_STATE state = PyGILState_Ensure();
    _drain_deferred_queue();
    Py_INCREF(obj);
    PyGILState_Release(state);
}

inline void _dec_ref(PyObject* obj)
{
    _enqueue_decref(obj);
}

struct PyObjectWrapper
{
private:
    std::shared_ptr<PyObject> _py_obj = nullptr;

    inline void share(const PyObjectWrapper& other) { this->_py_obj = other._py_obj; }

public:
    inline PyObjectWrapper() : _py_obj { nullptr } { }

    inline PyObjectWrapper(const PyObjectWrapper& other) : _py_obj { nullptr }
    {
        this->share(other);
    }

    inline PyObjectWrapper(PyObjectWrapper&& other) : _py_obj { nullptr } { this->share(other); }

    explicit PyObjectWrapper(PyObject* obj) : _py_obj { nullptr } { this->set_obj(obj); }

    ~PyObjectWrapper() { }

    inline PyObjectWrapper& operator=(PyObjectWrapper&& other)
    {
        this->share(other);
        return *this;
    }

    inline PyObjectWrapper& operator=(const PyObjectWrapper& other)
    {
        this->share(other);
        return *this;
    }

    inline void set_obj(PyObject* py_obj)
    {
        if (py_obj == nullptr)
        {
            // Wrapping null in shared_ptr would still invoke the deleter at
            // destruction, calling Py_DECREF(NULL) (UB).
            _py_obj.reset();
            return;
        }
        _py_obj = std::shared_ptr<PyObject>(py_obj, [](PyObject* p) { _dec_ref(p); });
        _inc_ref(py_obj);
    }

    inline PyObject* py_object() const { return _py_obj.get(); }

    inline bool is_null() const { return _py_obj == nullptr; }
};


// TODO: Add a function to create a memoryview from a pointer based on this code:
/*
template <typename T>
PyObject* create_memoryview_from_ptr(T* ptr, std::vector<std::size_t> shape)
{
    // Step 1: Create a capsule to manage the pointer's lifetime
    PyObject* capsule = PyCapsule_New(ptr, "cpp_buffer", nullptr);
    if (!capsule)
    {
        return NULL;
    }

    // Step 2: Fill the Py_buffer struct
    Py_buffer view;
    if (PyBuffer_FillInfo(
            &view, capsule, ptr,
            std::accumulate(std::begin(shape), std::end(shape), 1, std::multiplies<std::size_t>()),
            1, 1, PyBUF_READ)
        < 0)
    {
        Py_DECREF(capsule);
        return NULL;
    }


    view.ndim = 1;
    // view.shape = &size;
    view.strides = nullptr;
    view.suboffsets = nullptr;
    // view.format = "d"; //todo

    // Step 3: Create the memoryview
    PyObject* memoryview = PyMemoryView_FromBuffer(&view);
    if (!memoryview)
    {
        Py_DECREF(capsule);
        return NULL;
    }

    // Step 4: Decrement the capsule's refcount (memoryview holds a reference)
    Py_DECREF(capsule);

    return memoryview;
}
*/


// GIL held. SciQLopPlots.to_epoch_seconds, looked up once: set_position runs in drag loops.
// GIL held. SciQLopPlots.<name>, looked up once into \a cache, never released on purpose: it lives
// as long as the process.
static PyObject* _package_function(const char* name, PyObject*& cache)
{
    if (!cache)
    {
        PyObject* module = PyImport_ImportModule("SciQLopPlots");
        cache = module ? PyObject_GetAttrString(module, name) : nullptr;
        Py_XDECREF(module);
    }
    return cache;
}

static PyObject* _to_epoch_seconds_function()
{
    static PyObject* function = nullptr;
    return _package_function("to_epoch_seconds", function);
}

static PyObject* _native_contiguous_function()
{
    static PyObject* function = nullptr;
    return _package_function("_native_contiguous", function);
}

static bool _is_datetime_or_object_array(PyObject* obj)
{
    PyObject* dtype = PyObject_GetAttrString(obj, "dtype");
    PyObject* kind = dtype ? PyObject_GetAttrString(dtype, "kind") : nullptr;
    const char* text = kind && PyUnicode_Check(kind) ? PyUnicode_AsUTF8AndSize(kind, nullptr) : nullptr;
    const bool result = text && (text[0] == 'M' || text[0] == 'O');
    Py_XDECREF(kind);
    Py_XDECREF(dtype);
    PyErr_Clear();
    return result;
}

struct _FetchedError
{
    std::string message;
    bool is_value_error = false;
};

static _FetchedError _fetch_error()
{
    PyObject *type, *value, *traceback;
    PyErr_Fetch(&type, &value, &traceback);
    const bool is_value_error = type && PyErr_GivenExceptionMatches(type, PyExc_ValueError);
    PyObject* text = value ? PyObject_Str(value) : nullptr;
    const char* utf8 = text ? PyUnicode_AsUTF8AndSize(text, nullptr) : nullptr;
    std::string message = utf8 ? utf8 : "not a valid time array";
    Py_XDECREF(text);
    Py_XDECREF(type);
    Py_XDECREF(value);
    Py_XDECREF(traceback);
    PyErr_Clear();
    return { message, is_value_error };
}

// GIL held. NumPy cannot export datetime64 through the buffer protocol, so a datetime64 or object
// array of dates becomes a float64 array of epoch seconds (NaT as NaN, a gap). A new reference,
// or nullptr when obj is not such an array (error empty) or the converter refused it (error holds
// its message and exception kind, which say more than "not a numeric buffer").
static PyObject* _epoch_seconds_array(PyObject* obj, _FetchedError& error)
{
    PyObject* function = _is_datetime_or_object_array(obj) ? _to_epoch_seconds_function() : nullptr;
    PyObject* seconds = function ? PyObject_CallFunctionObjArgs(function, obj, Py_True, nullptr) : nullptr;
    if (function && !seconds)
        error = _fetch_error();
    PyErr_Clear();
    return seconds;
}

// GIL held, after a contiguous PyObject_GetBuffer failed: does obj export a strided view?
static bool _is_strided_buffer(PyObject* obj)
{
    PyErr_Clear();
    Py_buffer view;
    if (PyObject_GetBuffer(obj, &view, PyBUF_STRIDES | PyBUF_FORMAT) != 0)
    {
        PyErr_Clear();
        return false;
    }
    PyBuffer_Release(&view);
    return true;
}

struct _PyBuffer_impl
{
    Py_buffer buffer = { 0 };
    PyObjectWrapper py_obj;
    std::vector<std::size_t> shape;
    bool is_valid = false;
    bool is_row_major = true;
    std::vector<unsigned char> owned_bytes; // with no Python object: buffer points into them
    char owned_format[2] = { 0, 0 };

    _PyBuffer_impl() = default;

    explicit _PyBuffer_impl(PyObject* obj) { this->init_buffer(obj); }

    _PyBuffer_impl(std::vector<unsigned char> bytes, char format, std::size_t item_size,
                   std::vector<std::size_t> shape)
            : shape(std::move(shape))
            , is_valid(true)
            , owned_bytes(std::move(bytes))
            , owned_format { format, 0 }
    {
        this->buffer.buf = this->owned_bytes.data();
        this->buffer.len = static_cast<Py_ssize_t>(this->owned_bytes.size());
        this->buffer.itemsize = static_cast<Py_ssize_t>(item_size);
        this->buffer.format = this->owned_format;
    }

    ~_PyBuffer_impl() { this->release(); }

    // GIL held. Leaves is_valid set when obj exports a contiguous numeric buffer;
    // numeric_type tells a non-numeric format from no buffer at all.
    inline void acquire(PyObject* obj, bool& numeric_type)
    {
        numeric_type = true;
        this->is_valid = PyObject_GetBuffer(obj, &this->buffer,
                                            PyBUF_SIMPLE | PyBUF_READ | PyBUF_ANY_CONTIGUOUS
                                                | PyBUF_FORMAT)
            == 0;
        if (!this->is_valid)
        {
            PyErr_Clear();
            return;
        }
        static constexpr std::string_view numeric_formats = "bBhHiIlLqQfd";
        static constexpr std::string_view byte_orders = "@=<>!";
        const char* format = this->buffer.format;
        // A byte-order prefix ('>d': numpy's non-native order) is numeric but read as a plain native
        // code downstream: it goes through _native_contiguous first, like a strided view.
        const bool ordered = format != nullptr && byte_orders.find(format[0]) != std::string_view::npos;
        const char code = format == nullptr ? '\0' : (ordered ? format[1] : format[0]);
        numeric_type = code != '\0' && numeric_formats.find(code) != std::string_view::npos;
        if (!numeric_type || ordered)
        {
            // Release while we still hold the GIL: the ctor throws before
            // ~_PyBuffer_impl() ever runs, so this is the only chance to drop
            // the exporter ref PyObject_GetBuffer took (otherwise it leaks on
            // every rejected dtype).
            PyBuffer_Release(&this->buffer);
            this->is_valid = false;
        }
    }

    // GIL held. A strided or non-native byte-order numeric array: work on a C-contiguous native
    // copy (numpy makes it), as the datetime path works on epoch seconds.
    inline void acquire_native_copy(PyObject* obj, bool& numeric_type)
    {
        PyObject* function = _native_contiguous_function();
        PyObject* copy = function ? PyObject_CallFunctionObjArgs(function, obj, nullptr) : nullptr;
        if (function && !copy)
        {
            // It refused the array (a broadcast view): its message says why.
            const auto refused = _fetch_error();
            if (refused.is_value_error)
                throw std::invalid_argument(refused.message);
            throw std::runtime_error(refused.message);
        }
        PyErr_Clear();
        if (copy == nullptr || copy == obj)
        {
            Py_XDECREF(copy);
            return;
        }
        this->py_obj.set_obj(copy);
        Py_DECREF(copy);
        this->acquire(this->py_obj.py_object(), numeric_type);
    }

    inline void init_buffer(PyObject* obj)
    {
        this->py_obj.set_obj(obj);
        bool numeric_type = true;
        {
            auto scoped_gil = PyAutoScopedGIL();
            _drain_deferred_queue();
            this->acquire(obj, numeric_type);
            if (!this->is_valid)
            {
                _FetchedError converter_error;
                if (PyObject* seconds = _epoch_seconds_array(obj, converter_error))
                {
                    this->py_obj.set_obj(seconds);
                    Py_DECREF(seconds);
                    bool converted_is_numeric = true;
                    this->acquire(this->py_obj.py_object(), converted_is_numeric);
                }
                else if (!converter_error.message.empty())
                {
                    if (converter_error.is_value_error)
                        throw std::invalid_argument(converter_error.message);
                    throw std::runtime_error(converter_error.message);
                }
            }
            if (!this->is_valid && numeric_type)
                this->acquire_native_copy(obj, numeric_type);
            if (!this->is_valid && numeric_type && _is_strided_buffer(obj))
                throw std::runtime_error(
                    "array is not contiguous (a strided or reversed view): pass "
                    "numpy.ascontiguousarray(a) or a.copy()");
        }
        if (!this->is_valid)
            throw std::runtime_error(
                numeric_type ? "Failed to get buffer from object" : "Buffer must be a numeric type");
        this->is_row_major = PyBuffer_IsContiguous(&this->buffer, 'C') == 1;
        if (this->buffer.ndim > 0)
        {
            this->shape.resize(this->buffer.ndim);
            std::copy_n(this->buffer.shape, std::size(this->shape), std::begin(this->shape));
        }
        else
        {
            this->shape.resize(1);
            this->shape[0] = this->buffer.len / this->buffer.itemsize;
        }
    }

    inline void release()
    {
        if (this->is_valid && this->buffer.obj != nullptr)
        {
            _enqueue_buffer_release(this->buffer);
            this->is_valid = false;
            this->buffer = { 0 };
        }
    }
};

void SciQLopPyBuffer::share(const SciQLopPyBuffer& other)
{
    this->_impl = other._impl;
}

SciQLopPyBuffer::SciQLopPyBuffer() { }

SciQLopPyBuffer::SciQLopPyBuffer(const SciQLopPyBuffer& other)
{
    this->share(other);
}

SciQLopPyBuffer::SciQLopPyBuffer(SciQLopPyBuffer&& other) noexcept
{
    this->share(std::move(other));
}

SciQLopPyBuffer::SciQLopPyBuffer(PyObject* obj)
{
    this->_impl = std::shared_ptr<_PyBuffer_impl>(new _PyBuffer_impl(obj));
}

SciQLopPyBuffer::SciQLopPyBuffer(std::vector<unsigned char> bytes, char format,
                                 std::size_t item_size, std::vector<std::size_t> shape)
        : _impl(std::make_shared<_PyBuffer_impl>(std::move(bytes), format, item_size,
                                                 std::move(shape)))
{
}

SciQLopPyBuffer::~SciQLopPyBuffer() { }

SciQLopPyBuffer& SciQLopPyBuffer::operator=(const SciQLopPyBuffer& other)
{
    if (this != &other)
        this->share(other);
    return *this;
}

SciQLopPyBuffer& SciQLopPyBuffer::operator=(SciQLopPyBuffer&& other) noexcept
{
    if (this != &other)
        this->share(other);
    return *this;
}

bool SciQLopPyBuffer::is_valid() const
{
    if (this->_impl)
        return this->_impl->is_valid;
    return false;
}

const std::vector<std::size_t>& SciQLopPyBuffer::shape() const
{
    if (this->_impl)
        return this->_impl->shape;
    static std::vector<std::size_t> empty;
    return empty;
}

std::size_t SciQLopPyBuffer::ndim() const
{
    if (is_valid())
    {
        return std::size(this->_impl->shape);
    }
    return 0;
}

std::size_t SciQLopPyBuffer::size(std::size_t index) const
{
    if (is_valid())
    {
        if (static_cast<decltype(std::size(this->_impl->shape))>(index)
            < std::size(this->_impl->shape))
        {
            return this->_impl->shape[index];
        }
    }
    return 0;
}

double* SciQLopPyBuffer::data() const
{
    if (!is_valid())
        throw std::runtime_error("SciQLopPyBuffer::data() called on invalid buffer");
    if (_impl->buffer.format[0] != 'd')
        throw std::runtime_error(
            "SciQLopPyBuffer::data() called on non-double buffer; use raw_data() + format_code()");
    return reinterpret_cast<double*>(this->_impl->buffer.buf);
}

bool SciQLopPyBuffer::row_major() const
{
    if (is_valid())
    {
        return this->_impl->is_row_major;
    }
    return false;
}

char SciQLopPyBuffer::format_code() const
{
    if (is_valid() && _impl->buffer.format)
        return _impl->buffer.format[0];
    return '\0';
}

void* SciQLopPyBuffer::raw_data() const
{
    if (is_valid())
        return _impl->buffer.buf;
    return nullptr;
}

std::size_t SciQLopPyBuffer::item_size() const
{
    if (is_valid())
        return _impl->buffer.itemsize;
    return 0;
}

PyObject* SciQLopPyBuffer::py_object() const
{
    if (_impl)
        return this->_impl->py_obj.py_object();
    return nullptr;
}

std::size_t SciQLopPyBuffer::flat_size() const
{
    if (is_valid())
    {
        return this->_impl->buffer.len / this->_impl->buffer.itemsize;
    }
    return 0;
}

// Convert a Python list/tuple of buffer-protocol objects into PyBuffers.
// `SciQLopPyBuffer`'s constructor throws on non-numeric / non-buffer items; catching
// here drops the whole batch instead of letting the exception escape into the
// worker-thread event loop and call std::terminate. The caller treats an
// empty vector as "no data this round".
//
// Caller must hold the GIL (true for the three _GetDataPyCallable_impl::get_data
// overloads via PyAutoScopedGIL). Failures surface as a Python RuntimeWarning
// (via PyErr_WarnEx) so users can see, at the Python level, why their plot
// is empty; we also keep the qWarning for non-Python-facing logs.
inline void _warn_dropped_batch(const std::string& why)
{
    qWarning() << "[GetDataPyCallable] dropping data provider result:" << why.c_str();
    const std::string msg = "SciQLopPlots data provider returned " + why + " (dropping batch)";
    // PyErr_WarnEx returns -1 if the warning is upgraded to an exception by
    // Python's warning filters. In that case clear it so the next callable
    // invocation starts with a clean error state — the C++-side recovery
    // is the same either way.
    if (PyErr_WarnEx(PyExc_RuntimeWarning, msg.c_str(), 1) < 0)
        PyErr_Clear();
}

// None is "no data for this range". Anything else that can't be used sets \a why: the range path
// reports it as fetch_failed (J1), the others only warn.
inline std::vector<SciQLopPyBuffer> _collect_buffers(PyObject* res, std::string& why)
{
    std::vector<SciQLopPyBuffer> data;
    Py_ssize_t size = 0;
    PyObject* (*getitem)(PyObject*, Py_ssize_t) = nullptr;
    if (PyList_Check(res))
    {
        size = PyList_Size(res);
        getitem = PyList_GetItem;
    }
    else if (PyTuple_Check(res))
    {
        size = PyTuple_Size(res);
        getitem = PyTuple_GetItem;
    }
    else
    {
        if (res != Py_None)
        {
            PyObject* type_name = PyType_GetName(Py_TYPE(res));
            const char* name = type_name ? PyUnicode_AsUTF8AndSize(type_name, nullptr) : nullptr;
            why = std::string("an object of type ") + (name ? name : "?") + ", not a list or tuple of arrays";
            Py_XDECREF(type_name);
            PyErr_Clear();
            _warn_dropped_batch(why);
        }
        return data;
    }
    try
    {
        data.reserve(static_cast<std::size_t>(size));
        for (Py_ssize_t i = 0; i < size; ++i)
            data.emplace_back(getitem(res, i));
    }
    catch (const std::exception& e)
    {
        why = std::string("an unsupported buffer: ") + e.what();
        _warn_dropped_batch(why);
        data.clear();
    }
    return data;
}

inline std::vector<SciQLopPyBuffer> _collect_buffers(PyObject* res)
{
    std::string why;
    return _collect_buffers(res, why);
}

// A plain list/tuple, or {"data": [...], "color": c} for a batch that carries its
// own colour axis. The dict names the colour, so nothing is guessed from the
// number of buffers.
inline SciQLopPyDataBatch _dropped(std::string why)
{
    SciQLopPyDataBatch batch;
    batch.error = "SciQLopPlots data provider returned " + why;
    return batch;
}

inline SciQLopPyDataBatch _collect_batch(PyObject* res)
{
    std::string why;
    if (!PyDict_Check(res))
    {
        auto buffers = _collect_buffers(res, why);
        return why.empty() ? SciQLopPyDataBatch { std::move(buffers), {}, {} } : _dropped(why);
    }
    PyObject* data = PyDict_GetItemString(res, "data"); // borrowed
    PyObject* color = PyDict_GetItemString(res, "color"); // borrowed
    if (data == nullptr || color == nullptr)
    {
        why = "a dict without both 'data' and 'color' keys";
        _warn_dropped_batch(why);
        return _dropped(why);
    }
    auto buffers = _collect_buffers(data, why);
    if (!why.empty())
        return _dropped(why);
    if (buffers.empty())
        return {};
    try
    {
        return { std::move(buffers), SciQLopPyBuffer(color), {} };
    }
    catch (const std::exception& e)
    {
        why = std::string("an unsupported colour buffer: ") + e.what();
        _warn_dropped_batch(why);
        return _dropped(why);
    }
}

struct _GetDataPyCallable_impl
{
    PyObjectWrapper _py_obj;
    bool _is_valid = false;

    _GetDataPyCallable_impl() = default;
    _GetDataPyCallable_impl(const _GetDataPyCallable_impl&) = default;
    _GetDataPyCallable_impl(_GetDataPyCallable_impl&&) = default;

    _GetDataPyCallable_impl(PyObject* obj) { this->_init_callable(obj); }

    ~_GetDataPyCallable_impl() { }

    _GetDataPyCallable_impl& operator=(const _GetDataPyCallable_impl&) = default;
    _GetDataPyCallable_impl& operator=(_GetDataPyCallable_impl&&) = default;

    inline void _init_callable(PyObject* obj)
    {
        this->_py_obj.set_obj(obj);
        auto scoped_gil = PyAutoScopedGIL();
        _drain_deferred_queue();
        this->_is_valid = PyCallable_Check(obj);
    }

    inline SciQLopPyDataBatch get_data(double lower, double upper)
    {
        SciQLopPyDataBatch data;
        if (_is_valid)
        {
            auto scoped_gil = PyAutoScopedGIL();
            _drain_deferred_queue();
            auto args = PyTuple_New(2);
            if (args == nullptr)
            {
                PyErr_Clear();
                return data;
            }
            PyTuple_SetItem(args, 0, PyFloat_FromDouble(lower));
            PyTuple_SetItem(args, 1, PyFloat_FromDouble(upper));
            auto res = PyObject_CallObject(_py_obj.py_object(), args);
            Py_DECREF(args);
            if (res != nullptr)
            {
                data = _collect_batch(res);
                Py_DECREF(res);
            }
            else
                data.error = take_python_error();
        }
        return data;
    }

    inline std::vector<SciQLopPyBuffer> get_data(SciQLopPyBuffer x, SciQLopPyBuffer y)
    {
        std::vector<SciQLopPyBuffer> data;
        if (_is_valid)
        {
            auto scoped_gil = PyAutoScopedGIL();
            _drain_deferred_queue();
            auto* x_obj = x.py_object();
            auto* y_obj = y.py_object();
            if (x_obj == nullptr || y_obj == nullptr)
                return data;
            auto args = PyTuple_New(2);
            if (args == nullptr)
            {
                PyErr_Clear();
                return data;
            }
            Py_IncRef(x_obj);
            Py_IncRef(y_obj);
            PyTuple_SetItem(args, 0, x_obj);
            PyTuple_SetItem(args, 1, y_obj);
            auto res = PyObject_CallObject(_py_obj.py_object(), args);
            Py_DECREF(args);
            if (res != nullptr)
            {
                data = _collect_buffers(res);
                Py_DECREF(res);
            }
            else
                (void)take_python_error();
        }
        return data;
    }

    inline std::vector<SciQLopPyBuffer> get_data(SciQLopPyBuffer x, SciQLopPyBuffer y, SciQLopPyBuffer z)
    {
        std::vector<SciQLopPyBuffer> data;
        if (_is_valid)
        {
            auto scoped_gil = PyAutoScopedGIL();
            _drain_deferred_queue();
            auto* x_obj = x.py_object();
            auto* y_obj = y.py_object();
            auto* z_obj = z.py_object();
            if (x_obj == nullptr || y_obj == nullptr || z_obj == nullptr)
                return data;
            auto args = PyTuple_New(3);
            if (args == nullptr)
            {
                PyErr_Clear();
                return data;
            }
            Py_IncRef(x_obj);
            Py_IncRef(y_obj);
            Py_IncRef(z_obj);
            PyTuple_SetItem(args, 0, x_obj);
            PyTuple_SetItem(args, 1, y_obj);
            PyTuple_SetItem(args, 2, z_obj);
            auto res = PyObject_CallObject(_py_obj.py_object(), args);
            Py_DECREF(args);
            if (res != nullptr)
            {
                data = _collect_buffers(res);
                Py_DECREF(res);
            }
            else
                (void)take_python_error();
        }
        return data;
    }
};

void GetDataPyCallable::steal(GetDataPyCallable& other)
{
    if (is_valid())
        this->release();
    if (other.is_valid())
    {
        this->_impl = new _GetDataPyCallable_impl(other.py_object());
        other.release();
    }
}

void GetDataPyCallable::share(const GetDataPyCallable& other)
{
    if (is_valid())
        this->release();
    if (other.is_valid())
    {
        this->_impl = new _GetDataPyCallable_impl(other.py_object());
    }
}

SciQLopPyBuffer buffer_from_py(PyObject* value)
{
    if (value == Py_None)
        return {};
    if (!PyObject_CheckBuffer(value))
    {
        PyErr_SetString(PyExc_TypeError, "expected a NumPy array or a buffer, or None");
        return {};
    }
    try
    {
        return SciQLopPyBuffer(value);
    }
    catch (const std::invalid_argument& e)
    {
        PyErr_SetString(PyExc_ValueError, e.what());
        return {};
    }
    catch (const std::runtime_error& e)
    {
        PyErr_SetString(PyExc_TypeError, e.what());
        return {};
    }
}

double epoch_seconds_from_py(PyObject* value)
{
    if (PyFloat_Check(value) || PyLong_Check(value))
    {
        const double seconds = PyFloat_AsDouble(value);
        return (seconds == -1.0 && PyErr_Occurred()) ? std::nan("") : seconds;
    }
    PyObject* function = _to_epoch_seconds_function();
    PyObject* seconds = function ? PyObject_CallFunctionObjArgs(function, value, nullptr) : nullptr;
    const double result = seconds ? PyFloat_AsDouble(seconds) : -1.0;
    Py_XDECREF(seconds);
    return (result == -1.0 && PyErr_Occurred()) ? std::nan("") : result;
}

PyObject* datetime_from_timestamp(double timestamp)
{
    // Through Python: the datetime C API is not part of the stable ABI.
    PyObject* datetime_module = PyImport_ImportModule("datetime");
    if (!datetime_module)
        return nullptr;
    PyObject* datetime_type = PyObject_GetAttrString(datetime_module, "datetime");
    PyObject* utc = PyObject_GetAttrString(datetime_module, "UTC");
    Py_DECREF(datetime_module);
    PyObject* result = datetime_type && utc
        ? PyObject_CallMethod(datetime_type, "fromtimestamp", "dO", timestamp, utc)
        : nullptr;
    Py_XDECREF(datetime_type);
    Py_XDECREF(utc);
    return result;
}

GetDataPyCallable::GetDataPyCallable(PyObject* obj)
{
    this->_impl = new _GetDataPyCallable_impl(obj);
}

GetDataPyCallable::GetDataPyCallable() { }

GetDataPyCallable::GetDataPyCallable(const GetDataPyCallable& other)
{
    share(other);
}

GetDataPyCallable::GetDataPyCallable(GetDataPyCallable&& other)
{
    steal(other);
}

GetDataPyCallable& GetDataPyCallable::operator=(const GetDataPyCallable& other)
{
    if (this != &other)
    {
        share(other);
    }
    return *this;
}

GetDataPyCallable::~GetDataPyCallable()
{
    release();
}

GetDataPyCallable& GetDataPyCallable::operator=(GetDataPyCallable&& other)
{
    if (this != &other)
    {
        steal(other);
    }
    return *this;
}

PyObject* GetDataPyCallable::py_object() const
{
    if (this->_impl)
        return this->_impl->_py_obj.py_object();
    return nullptr;
}

bool GetDataPyCallable::is_valid() const
{
    return this->_impl && this->_impl->_is_valid;
}

void GetDataPyCallable::release()
{
    if (this->_impl)
    {
        delete this->_impl;
        this->_impl = nullptr;
    }
}

SciQLopPyDataBatch GetDataPyCallable::get_data(double lower, double upper)
{
    if (this->_impl)
        return this->_impl->get_data(lower, upper);
    return {};
}

std::vector<SciQLopPyBuffer> GetDataPyCallable::get_data(SciQLopPyBuffer x, SciQLopPyBuffer y)
{
    if (this->_impl)
        return this->_impl->get_data(x, y);
    return {};
}

std::vector<SciQLopPyBuffer> GetDataPyCallable::get_data(SciQLopPyBuffer x, SciQLopPyBuffer y, SciQLopPyBuffer z)
{
    if (this->_impl)
        return this->_impl->get_data(x, y, z);
    return {};
}
