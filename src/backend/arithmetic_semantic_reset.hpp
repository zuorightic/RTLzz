#pragma once
#include "backend/arithmetic_semantic_fanout.hpp"
namespace pred::beir::arithmetic {
NumericalFeatures semanticResetOperatorFeatures(const llvm::json::Object& query);
llvm::json::Object semanticResetReductionFeatures(const llvm::json::Object& query);
llvm::json::Array semanticResetBaseStateFeatures(const llvm::json::Object& query);
llvm::json::Array semanticResetStateFeatures(const llvm::json::Object& query,const llvm::json::Object& context);
llvm::json::Object evaluateSemanticReset(const llvm::json::Object& model,const std::string& kind,const llvm::json::Object& query,bool diagnostic);
}
