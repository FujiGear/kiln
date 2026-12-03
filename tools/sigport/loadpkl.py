# SPDX-License-Identifier: MIT
"""Restricted cache loader from the patch-resilience study. Pickle caches are untrusted."""
import pickle
import array
import builtins


class R(pickle.Unpickler):
    def find_class(self, module, name):
        if module == 'array' and name in ('array', '_array_reconstructor'):
            return getattr(array, name)
        if module == 'builtins' and name in ('set', 'frozenset', 'bytearray', 'dict', 'list', 'tuple', 'bytes',
                                             'int', 'str', 'float', 'complex', 'range', 'slice'):
            return getattr(builtins, name)
        if module == 'collections' and name in ('OrderedDict', 'defaultdict'):
            import collections
            return getattr(collections, name)
        if module == 'copyreg' and name == '_reconstructor':
            import copyreg
            return copyreg._reconstructor
        raise pickle.UnpicklingError(f'blocked {module}.{name}')


def load(path):
    with open(path, 'rb') as f:
        return R(f).load()
