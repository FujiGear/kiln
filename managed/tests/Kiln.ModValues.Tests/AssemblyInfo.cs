// SPDX-License-Identifier: MIT
// ModValueDeclared keeps one process-wide registry text and test sink: every ModValueDefinitions that activates or
// retires a definition publishes to it. Test classes running side by side (StreamTests' bulk:v000.. values next to
// ModValueDeclaredTests) wrote into each other's sink, so ModValueDeclaredTests failed by timing. One class at a time.
using Xunit;

[assembly: CollectionBehavior(DisableTestParallelization = true)]
