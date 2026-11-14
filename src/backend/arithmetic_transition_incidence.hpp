#pragma once
#include "backend/arithmetic_semantic_reset.hpp"
namespace pred::beir::arithmetic {
NumericalFeatures transitionIncidenceOperatorFeatures(const llvm::json::Object& query);
llvm::json::Object transitionIncidenceReductionFeatures(const llvm::json::Object& query);
llvm::json::Array transitionIncidenceBaseStateFeatures(const llvm::json::Object& query);
llvm::json::Array transitionIncidenceStateFeatures(const llvm::json::Object& query,const llvm::json::Object& context);
llvm::json::Object evaluateTransitionIncidence(const llvm::json::Object& model,const std::string& kind,const llvm::json::Object& query,bool diagnostic);
}
