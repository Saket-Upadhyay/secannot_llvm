#include "llvm/Transforms/Instrumentation/GatePlacement.h"

#include "llvm/Support/Debug.h"
#include "llvm/Support/raw_ostream.h"

#include "privilegedomains.h"

#include <ctime>
#include <fstream>
#include <iterator>

#include <google/protobuf/text_format.h>

#define DEBUG_TYPE "gate-placement"

namespace llvm {

namespace {

class ProtobufGatePlacementPolicy final : public GatePlacementPolicy {
public:
  explicit ProtobufGatePlacementPolicy(PrivilegeDomains Domains)
      : Domains_(std::move(Domains)) {}

  GatePlacementFunctionDomainInfo
  getFunctionDomainInfo(StringRef FuncName) const override {
    GatePlacementFunctionDomainInfo Info;

    const auto &SubjectMap = Domains_.subject_map();
    for (const auto &Domain : SubjectMap.subject_domains()) {
      const int SubjectCount = Domain.subjects_size();
      const int InternalCount = Domain.is_internal_size();
      for (int I = 0; I < SubjectCount; ++I) {
        if (Domain.subjects(I) == FuncName) {
          Info.Domain = Domain.name();
          Info.Found = true;
          Info.IsInternal = I < InternalCount ? Domain.is_internal(I) : false;
          return Info;
        }
      }
    }

    return Info;
  }

  std::string getObjectDomain(StringRef ObjectName) const override {
    const auto &ObjectMap = Domains_.object_map();
    for (const auto &Domain : ObjectMap.object_domains()) {
      for (const auto &Object : Domain.objects()) {
        if (Object == ObjectName)
          return Domain.name();
      }
    }
    return "DefaultObjectDomain";
  }

private:
  PrivilegeDomains Domains_;
};

} // namespace

void GatePlacementMetrics::reset() {
  *this = GatePlacementMetrics();
}

GatePlacementPass::GatePlacementPass() = default;

GatePlacementPass::GatePlacementPass(std::unique_ptr<GatePlacementPolicy> Policy)
    : Policy_(std::move(Policy)), HasPolicy_(Policy_ != nullptr) {}

bool GatePlacementPass::loadPolicyFromFixedPath() {
  std::ifstream ProtoFile(kPolicyPath, std::ios::binary);
  if (!ProtoFile) {
    warnPolicySkip("missing policy file");
    return false;
  }

  PrivilegeDomains LoadedDomains;
  if (!LoadedDomains.ParseFromIstream(&ProtoFile)) {
    ProtoFile.close();
    ProtoFile.open(kPolicyPath, std::ios::in);
    std::string ProtoText((std::istreambuf_iterator<char>(ProtoFile)),
                          std::istreambuf_iterator<char>());
    google::protobuf::TextFormat::Parser Parser;
    if (!Parser.ParseFromString(ProtoText, &LoadedDomains)) {
      warnPolicySkip("failed to parse policy file");
      return false;
    }
  }

  Policy_ = std::make_unique<ProtobufGatePlacementPolicy>(std::move(LoadedDomains));
  HasPolicy_ = Policy_ != nullptr;
  return true;
}

void GatePlacementPass::warnPolicySkip(const std::string &Reason) const {
  errs() << "[gate-placement] warning: skipping pass '" << kPipelineName
         << "' because " << Reason << ": " << kPolicyPath << "\n";
}

PreservedAnalyses GatePlacementPass::run(Module &M, ModuleAnalysisManager &AM) {
  (void)AM;

  if (!HasPolicy_ && !loadPolicyFromFixedPath())
    return PreservedAnalyses::all();

  LLVM_DEBUG(dbgs() << "[gate-placement][stage] Running staged GatePlacementPass on module: "
                    << M.getName() << "\n");

  Metrics_.reset();
  resetSectionAssignments();
  Metrics_.ModuleName = std::string(M.getName());
  Metrics_.InstructionsBeforePass = countInstructions(M);

  // TODO: Port and replace this shim with full logic from gateplacementpass.cpp.
  bool Modified = runOnModule(M, this);

  Metrics_.InstructionsAfterPass = countInstructions(M);

#ifndef NDEBUG
  logMetrics();
#endif

  return Modified ? PreservedAnalyses::none() : PreservedAnalyses::all();
}

bool GatePlacementPass::runOnModule(Module &TargetModule,
                                    GatePlacementPass *Pass) {
  (void)TargetModule;
  (void)Pass;
  // TODO: Port instrumentation and section placement logic.
  return false;
}

std::string GatePlacementPass::getFunctionDomain(const std::string &FuncName) const {
  return getFunctionDomainInfo(FuncName).Domain;
}

GatePlacementPass::FunctionDomainInfo
GatePlacementPass::getFunctionDomainInfo(const std::string &FuncName) const {
  if (!Policy_)
    return FunctionDomainInfo();
  return Policy_->getFunctionDomainInfo(FuncName);
}

std::string GatePlacementPass::getObjectDomain(const std::string &ObjectName) const {
  if (!Policy_)
    return "DefaultObjectDomain";
  return Policy_->getObjectDomain(ObjectName);
}

bool GatePlacementPass::assignSectionToGlobal(GlobalValue &GV,
                                              GatePlacementPass *Pass) {
  (void)GV;
  (void)Pass;
  return false;
}

size_t GatePlacementPass::countInstructions(const Module &M) const {
  size_t Count = 0;
  for (const auto &F : M) {
    if (F.isDeclaration())
      continue;
    for (const auto &BB : F)
      Count += BB.size();
  }
  return Count;
}

void GatePlacementPass::saveMetricsToFile(const std::string &Filename) const {
  std::ofstream File(Filename, std::ios::app);
  if (!File.is_open())
    return;

  File << "module,timestamp\n";
  File << Metrics_.ModuleName << "," << std::time(nullptr) << "\n";
}

void GatePlacementPass::logMetrics() const {
  LLVM_DEBUG(dbgs() << "[gate-placement] module=" << Metrics_.ModuleName
                    << " instr_before=" << Metrics_.InstructionsBeforePass
                    << " instr_after=" << Metrics_.InstructionsAfterPass << "\n");
}

void GatePlacementPass::resetSectionAssignments() {
  SectionAssignments_.clear();
  SectionAssignmentKeys_.clear();
}

void GatePlacementPass::recordSectionAssignment(std::string Kind,
                                                std::string Symbol,
                                                std::string Domain,
                                                std::string Section) const {
  const std::string Key = Kind + "|" + Symbol + "|" + Domain + "|" + Section;
  if (!SectionAssignmentKeys_.insert(Key).second)
    return;

  SectionAssignments_.push_back(
      SectionAssignmentEntry{std::move(Kind), std::move(Symbol),
                             std::move(Domain), std::move(Section)});
}

void GatePlacementPass::saveSectionAssignmentsToFile(
    const std::string &Filename) const {
  std::ofstream File(Filename, std::ios::app);
  if (!File.is_open())
    return;

  for (const auto &Entry : SectionAssignments_) {
    File << Entry.Kind << "," << Entry.Symbol << "," << Entry.Domain << ","
         << Entry.Section << "\n";
  }
}

} // namespace llvm

