#pragma once

namespace reqviz {
class Diagnostics;
struct Model;

class Validator {
public:
    // The model must have its expression references collected before validation.
    static void validate(const Model& model, Diagnostics& diagnostics);
};
}  // namespace reqviz
