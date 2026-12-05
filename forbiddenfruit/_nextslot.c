#define PY_SSIZE_T_CLEAN
#include <Python.h>

static PyObject *callbacks = NULL;
static PyObject *original_slots = NULL;

/*
 * Find the callback registered for the concrete type or one of its
 * base types. This preserves normal inherited slot behaviour.
 */
static PyObject *
find_callback(PyObject *self)
{
    PyTypeObject *type = Py_TYPE(self);
    PyObject *mro = type->tp_mro;

    if (mro != NULL && PyTuple_Check(mro)) {
        Py_ssize_t i;
        for (i = 0; i < PyTuple_GET_SIZE(mro); i++) {
            PyObject *base = PyTuple_GET_ITEM(mro, i);
            PyObject *callback = PyDict_GetItemWithError(callbacks, base);

            if (callback != NULL) {
                return callback;  /* borrowed reference */
            }
            if (PyErr_Occurred()) {
                return NULL;
            }
        }
    }

    PyErr_SetString(
        PyExc_RuntimeError,
        "forbiddenfruit: missing __next__ callback"
    );
    return NULL;
}

/*
 * Native tp_iternext implementation.
 *
 * Unlike a ctypes callback, this can return NULL while preserving
 * the Python exception raised by the callback.
 */
static PyObject *
next_trampoline(PyObject *self)
{
    PyObject *callback = find_callback(self);
    PyObject *result;

    if (callback == NULL) {
        return NULL;
    }

    Py_INCREF(callback);
    result = PyObject_CallFunctionObjArgs(callback, self, NULL);
    Py_DECREF(callback);

    return result;
}

static PyObject *
install(PyObject *module, PyObject *args)
{
    PyObject *type_obj;
    PyObject *callback;
    PyObject *saved;
    PyTypeObject *type;
    int has_original;

    if (!PyArg_ParseTuple(args, "OO:install", &type_obj, &callback)) {
        return NULL;
    }

    if (!PyType_Check(type_obj)) {
        PyErr_SetString(PyExc_TypeError, "expected a type");
        return NULL;
    }

    if (!PyCallable_Check(callback)) {
        PyErr_SetString(PyExc_TypeError, "callback must be callable");
        return NULL;
    }

    type = (PyTypeObject *)type_obj;

    saved = PyDict_GetItemWithError(original_slots, type_obj);
    if (saved == NULL && PyErr_Occurred()) {
        return NULL;
    }
    has_original = (saved != NULL);

    /*
     * Keep the original slot only on the first installation.
     * PyLong_FromVoidPtr(NULL) is valid and records a NULL slot.
     */
    if (!has_original) {
        saved = PyLong_FromVoidPtr((void *)type->tp_iternext);
        if (saved == NULL) {
            return NULL;
        }

        if (PyDict_SetItem(original_slots, type_obj, saved) < 0) {
            Py_DECREF(saved);
            return NULL;
        }
        Py_DECREF(saved);
    }

    if (PyDict_SetItem(callbacks, type_obj, callback) < 0) {
        if (!has_original) {
            if (PyDict_DelItem(original_slots, type_obj) < 0) {
                PyErr_Clear();
            }
        }
        return NULL;
    }

    type->tp_iternext = next_trampoline;

    Py_RETURN_NONE;
}

static PyObject *
restore(PyObject *module, PyObject *type_obj)
{
    PyObject *saved;
    PyTypeObject *type;
    void *original;

    if (!PyType_Check(type_obj)) {
        PyErr_SetString(PyExc_TypeError, "expected a type");
        return NULL;
    }

    saved = PyDict_GetItemWithError(original_slots, type_obj);
    if (saved == NULL) {
        if (!PyErr_Occurred()) {
            PyErr_SetString(
                PyExc_KeyError,
                "no __next__ patch registered for this type"
            );
        }
        return NULL;
    }

    original = PyLong_AsVoidPtr(saved);
    if (original == NULL && PyErr_Occurred()) {
        return NULL;
    }

    type = (PyTypeObject *)type_obj;
    type->tp_iternext = (iternextfunc)original;

    if (PyDict_DelItem(callbacks, type_obj) < 0) {
        return NULL;
    }

    if (PyDict_DelItem(original_slots, type_obj) < 0) {
        return NULL;
    }

    Py_RETURN_NONE;
}

static PyMethodDef methods[] = {
    {"install", install, METH_VARARGS, "Install a native __next__ trampoline."},
    {"restore", restore, METH_O, "Restore the original tp_iternext slot."},
    {NULL, NULL, 0, NULL}
};

static struct PyModuleDef module = {
    PyModuleDef_HEAD_INIT,
    "_nextslot",
    "Native tp_iternext trampoline for forbiddenfruit.",
    -1,
    methods
};

PyMODINIT_FUNC
PyInit__nextslot(void)
{
    PyObject *m = PyModule_Create(&module);
    if (m == NULL) {
        return NULL;
    }

    callbacks = PyDict_New();
    original_slots = PyDict_New();

    if (callbacks == NULL || original_slots == NULL) {
        Py_XDECREF(callbacks);
        Py_XDECREF(original_slots);
        Py_DECREF(m);
        return NULL;
    }

    return m;
}
