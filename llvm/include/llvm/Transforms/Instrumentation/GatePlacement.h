#ifndef LLVM_TRANSFORMS_INSTRUMENTATION_GATEPLACEMENT_H
#define LLVM_TRANSFORMS_INSTRUMENTATION_GATEPLACEMENT_H

#include "llvm/IR/Module.h"
#include "llvm/IR/PassManager.h"
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace llvm {

struct GatePlacementMetrics {
  size_t TotalCallsFound = 0;
  size_t DirectCalls = 0;
  size_t IndirectCalls = 0;
  size_t IntrinsicCalls = 0;
  size_t InlineAsmCalls = 0;

  size_t SameDomainCalls = 0;
  size_t CrossDomainCalls = 0;
  size_t UnknownDomainCalls = 0;
  size_t DomainSwitchesDetected = 0;

  size_t CallsEligibleForWrapping = 0;
  size_t CallsActuallyWrapped = 0;
  size_t CallsSkippedTooManyArgs = 0;
  size_t CallsSkippedUnsupportedTypes = 0;
  size_t CallsSkippedNotDomainSwitch = 0;
  size_t CallsSkippedInternal = 0;
  size_t CallsSkippedOtherReasons = 0;

  size_t InstructionsBeforePass = 0;
  size_t InstructionsAfterPass = 0;
  size_t FunctionsProcessed = 0;
  size_t GlobalVariablesProcessed = 0;

  size_t AssignedObjectSections = 0;
  size_t SkippedObjectSections = 0;
  size_t AssignedFunctionSections = 0;
  size_t SkippedFunctionSections = 0;

  std::string ModuleName;

  void reset();
};

struct GatePlacementFunctionDomainInfo {
  std::string Domain = "DefaultSubjectDomain";
  bool IsInternal = false;
  bool Found = false;
};

// Thin policy boundary for staged in-tree migration.
class GatePlacementPolicy {
public:
  virtual ~GatePlacementPolicy() = default;
  virtual GatePlacementFunctionDomainInfo
  getFunctionDomainInfo(StringRef FuncName) const = 0;
  virtual std::string getObjectDomain(StringRef ObjectName) const = 0;
};

class GatePlacementPass : public PassInfoMixin<GatePlacementPass> {
public:
  using FunctionDomainInfo = GatePlacementFunctionDomainInfo;

  struct SectionAssignmentEntry {
    std::string Kind;
    std::string Symbol;
    std::string Domain;
    std::string Section;
  };

  GatePlacementPass();
  explicit GatePlacementPass(std::unique_ptr<GatePlacementPolicy> Policy);

  PreservedAnalyses run(Module &M, ModuleAnalysisManager &AM);
  bool runOnModule(Module &TargetModule, GatePlacementPass *Pass);

  std::string getFunctionDomain(const std::string &FuncName) const;
  FunctionDomainInfo getFunctionDomainInfo(const std::string &FuncName) const;
  std::string getObjectDomain(const std::string &ObjectName) const;
  bool assignSectionToGlobal(GlobalValue &GV, GatePlacementPass *Pass);

private:
  static constexpr const char *KPolicyPath = "/etc/hercules/llvmpolicy/privilege.pb";
  static constexpr const char *KPipelineName = "gate-placement";
  static constexpr StringLiteral KDataSectionPrefix = ".data.";
  static constexpr StringLiteral KFunctionSectionPrefix = ".text.";
  static constexpr StringLiteral KDebugOutputDir = "/tmp/sectionassignlogs";
  bool loadPolicyFromFixedPath();
  void warnPolicySkip(const std::string &Reason) const;

  size_t countInstructions(const Module &M) const;
  void saveMetricsToFile(const std::string &Filename) const;
  void logMetrics() const;
  void resetSectionAssignments();
  void recordSectionAssignment(std::string Kind, std::string Symbol,
                               std::string Domain, std::string Section) const;
  void saveSectionAssignmentsToFile(const std::string &Filename) const;

  std::unique_ptr<GatePlacementPolicy> Policy;
  bool HasPolicy = false;
  GatePlacementMetrics Metrics;
  mutable std::vector<SectionAssignmentEntry> SectionAssignments;
  mutable std::set<std::string> SectionAssignmentKeys;
};

} // namespace llvm

#endif // LLVM_TRANSFORMS_INSTRUMENTATION_GATEPLACEMENT_H

