#include "llvm/Transforms/Instrumentation/GatePlacement.h"
// Use above in the in-tree
// #include "../../../include/llvm/Transforms/Instrumentation/GatePlacement.h"

#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Debug.h"
#include "llvm/Support/raw_ostream.h"

#include "privilegedomains.h"

#include <cctype>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

#include <llvm/IR/Constants.h>
#include <llvm/TargetParser/Triple.h>
#include <google/protobuf/text_format.h>

#define DEBUG_TYPE "gate-placement"

namespace llvm {

namespace {

static cl::opt<bool> GatePlacementWarnPolicySkip(
    "gate-placement-warn-policy-skip", cl::Hidden, cl::init(false),
    cl::desc("Emit gate-placement warnings when policy loading fails"));

std::string sanitizeForFilename(std::string S) {
  for (char &C : S) {
    if (!(std::isalnum(static_cast<unsigned char>(C)) || C == '_' || C == '-' ||
          C == '.'))
      C = '_';
  }

  if (S.empty())
    S = "module";

  return S;
}

std::string moduleBaseName(StringRef ModuleName) {
  std::filesystem::path P(ModuleName.str());
  if (P.has_filename())
    return sanitizeForFilename(P.filename().string());
  return sanitizeForFilename(ModuleName.str());
}

std::string makeRunToken() {
  const auto Now = std::chrono::system_clock::now().time_since_epoch();
  return std::to_string(
      std::chrono::duration_cast<std::chrono::microseconds>(Now).count());
}

std::string stripPlusNumericSuffix(StringRef Name) {
  size_t PlusPos = Name.rfind('+');
  if (PlusPos == StringRef::npos || PlusPos == 0 || PlusPos == Name.size() - 1)
    return Name.str();

  for (size_t I = PlusPos + 1; I < Name.size(); ++I) {
    if (!std::isdigit(static_cast<unsigned char>(Name[I])))
      return Name.str();
  }

  return Name.substr(0, PlusPos).str();
}

bool isLLVMReservedGlobal(StringRef Name) {
  if (Name.starts_with("llvm."))
    return true;

  static const std::set<std::string> Reserved = {
      "llvm.used", "llvm.compiler.used", "llvm.global_ctors",
      "llvm.global_dtors", "llvm.global.annotations"};
  return Reserved.count(Name.str()) > 0;
}

std::string sanitizeForSection(std::string S) {
  for (char &C : S) {
    if (!(std::isalnum(static_cast<unsigned char>(C)) || C == '_'))
      C = '_';
  }

  if (S.empty())
    S = "anon";

  if (std::isdigit(static_cast<unsigned char>(S[0])))
    S.insert(S.begin(), '_');

  return S;
}

bool isMachO(const Module &M) {
  Triple T(M.getTargetTriple());
  return T.isOSBinFormatMachO();
}

std::string computeSectionForDomain(const Module &M, StringRef Domain,
                                           bool IsFunction,
                                           StringRef ElfPrefix) {
  std::string SectBase = sanitizeForSection(Domain.str());

  if (isMachO(M)) {
    return IsFunction ? std::string("__TEXT,") + SectBase
                      : std::string("__DATA,") + SectBase;
  }

  return (ElfPrefix + SectBase).str();
}

class ProtobufGatePlacementPolicy final : public GatePlacementPolicy {
public:
  explicit ProtobufGatePlacementPolicy(PrivilegeDomains Domains)
      : Domains(std::move(Domains)) {}

  GatePlacementFunctionDomainInfo
  getFunctionDomainInfo(StringRef FuncName) const override {
    GatePlacementFunctionDomainInfo Info;

    const auto &SubjectMap = Domains.subject_map();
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
    const std::string NormalizedName = stripPlusNumericSuffix(ObjectName);
    const auto &ObjectMap = Domains.object_map();
    for (const auto &Domain : ObjectMap.object_domains()) {
      for (const auto &Object : Domain.objects()) {
        if (stripPlusNumericSuffix(Object) == NormalizedName)
          return Domain.name();
      }
    }
    return "DefaultObjectDomain";
  }

private:
  PrivilegeDomains Domains;
};

} // namespace

    // ============================================================================
// LLVM IR HELPER FUNCTIONS
// ============================================================================

/// Visit all constant references recursively
static void visitConstantRefs(const llvm::Constant* C,
                              llvm::SmallPtrSetImpl<const llvm::Constant*>& Seen,
                              llvm::function_ref<void(llvm::GlobalValue&)> OnGv)
{
    if (!C || Seen.count(C))
    {
        return;
    }

    Seen.insert(C);

    if (auto* GV = llvm::dyn_cast<llvm::GlobalValue>(C))
    {
        OnGv(const_cast<llvm::GlobalValue&>(*GV));
    }

    if (auto* CE = llvm::dyn_cast<llvm::ConstantExpr>(C))
    {
        for (auto& Op : CE->operands())
        {
            visitConstantRefs(llvm::dyn_cast<llvm::Constant>(Op), Seen, OnGv);
        }
    }
    else if (auto* CA = llvm::dyn_cast<llvm::ConstantAggregate>(C))
    {
        for (auto& Op : CA->operands())
        {
            visitConstantRefs(llvm::dyn_cast<llvm::Constant>(Op), Seen, OnGv);
        }
    }
}

void GatePlacementMetrics::reset() {
  *this = GatePlacementMetrics();
}

GatePlacementPass::GatePlacementPass() = default;

GatePlacementPass::GatePlacementPass(std::unique_ptr<GatePlacementPolicy> Policy)
    : Policy(std::move(Policy)), HasPolicy(Policy != nullptr) {}

bool GatePlacementPass::loadPolicyFromFixedPath() {
  std::ifstream ProtoFile(KPolicyPath, std::ios::binary);
  if (!ProtoFile) {
    warnPolicySkip("missing policy file");
    return false;
  }

  PrivilegeDomains LoadedDomains;
  if (!LoadedDomains.ParseFromIstream(&ProtoFile)) {
    ProtoFile.close();
    ProtoFile.open(KPolicyPath, std::ios::in);
    std::string ProtoText((std::istreambuf_iterator<char>(ProtoFile)),
                          std::istreambuf_iterator<char>());
    google::protobuf::TextFormat::Parser Parser;
    if (!Parser.ParseFromString(ProtoText, &LoadedDomains)) {
      warnPolicySkip("failed to parse policy file");
      return false;
    }
  }

  Policy = std::make_unique<ProtobufGatePlacementPolicy>(std::move(LoadedDomains));
  HasPolicy = Policy != nullptr;
  return true;
}

void GatePlacementPass::warnPolicySkip(const std::string &Reason) const {
  if (!GatePlacementWarnPolicySkip)
    return;
  errs() << "[gate-placement] warning: skipping pass '" << KPipelineName
         << "' because " << Reason << ": " << KPolicyPath << "\n";
}

PreservedAnalyses GatePlacementPass::run(Module &M, ModuleAnalysisManager &AM) {
  (void)AM;

  if (!HasPolicy && !loadPolicyFromFixedPath())
    return PreservedAnalyses::all();

  LLVM_DEBUG(dbgs() << "[gate-placement][stage] Running staged GatePlacementPass on module: "
                    << M.getName() << "\n");

  Metrics.reset();
  resetSectionAssignments();
  Metrics.ModuleName = std::string(M.getName());
  Metrics.InstructionsBeforePass = countInstructions(M);

  // In-tree staged pass currently ports section placement behavior.
  bool Modified = runOnModule(M, this);

  Metrics.InstructionsAfterPass = countInstructions(M);

#ifndef NDEBUG
  logMetrics();

  std::error_code EC;
  std::filesystem::create_directories(KDebugOutputDir.str(), EC);
  if (EC) {
    errs() << "[gate-placement] warning: unable to create debug output directory: "
           << KDebugOutputDir << " (" << EC.message() << ")\n";
  } else {
    const std::string ModuleBase = moduleBaseName(Metrics.ModuleName);
    const std::string RunToken = makeRunToken();
    const std::string Prefix =
        (std::filesystem::path(KDebugOutputDir.str()) /
         (ModuleBase + "." + RunToken))
            .string();

    saveMetricsToFile(Prefix + ".log");
    saveSectionAssignmentsToFile(Prefix + ".csv");
  }
#endif

  return Modified ? PreservedAnalyses::none() : PreservedAnalyses::all();
}

bool GatePlacementPass::runOnModule(Module &TargetModule,
                                    GatePlacementPass *Pass) {
  bool Modified = false;

  // Traverse initializer graphs to catch referenced global objects.
  {
    llvm::SmallPtrSet<const llvm::Constant *, 32> Seen;
    for (auto &GV : TargetModule.globals()) {
      if (GV.hasInitializer()) {
        visitConstantRefs(GV.getInitializer(), Seen,
                          [&](llvm::GlobalValue & /*RefGV*/) {
                            // Sections will be assigned at the end.
                          });
      }
    }
  }

  LLVM_DEBUG(dbgs() << "[gate-placement][stage] [START] Section Assignment Logic\n");

  for (auto &GV : TargetModule.globals()) {
    Modified |= assignSectionToGlobal(GV, Pass);
    Pass->Metrics.GlobalVariablesProcessed++;
  }

  for (auto &GA : TargetModule.aliases()) {
    Modified |= assignSectionToGlobal(GA, Pass);
    Pass->Metrics.GlobalVariablesProcessed++;
  }

  for (auto &GIF : TargetModule.ifuncs()) {
    Modified |= assignSectionToGlobal(GIF, Pass);
    Pass->Metrics.GlobalVariablesProcessed++;
  }

  for (auto &F : TargetModule) {
    if (F.isDeclaration())
      continue;

    const std::string FuncName = F.getName().str();
    const std::string FuncDomain = Pass->getFunctionDomain(FuncName);

    if (!FuncDomain.empty() && FuncDomain != "DefaultSubjectDomain") {
      if (auto ExistingSection = F.getSection(); !ExistingSection.empty()) {
        Pass->recordSectionAssignment("preserve_subject", FuncName, FuncDomain,
                                      ExistingSection.str());
        Pass->Metrics.SkippedFunctionSections++;
        LLVM_DEBUG(dbgs() << "[gate-placement] [preserve-subject-section] "
                          << FuncName << " keeps existing section="
                          << ExistingSection << "\n");
        continue;
      }

      std::string FSect = computeSectionForDomain(
          TargetModule, FuncDomain, /*IsFunction=*/true, KFunctionSectionPrefix);
      F.setSection(FSect);
      Modified = true;
      Pass->recordSectionAssignment("function", FuncName, FuncDomain, FSect);
      Pass->Metrics.AssignedFunctionSections++;
      LLVM_DEBUG(dbgs() << "[gate-placement] [function-section] " << FuncName
                        << " -> " << FuncDomain << " section=" << FSect
                        << "\n");
    } else {
      LLVM_DEBUG(dbgs() << "[gate-placement] [no SD] " << FuncName << "\n");
    }
  }

  {
    llvm::SmallPtrSet<const llvm::Constant *, 32> Seen;
    for (auto &GV : TargetModule.globals()) {
      if (GV.hasInitializer()) {
        visitConstantRefs(GV.getInitializer(), Seen,
                          [&](llvm::GlobalValue &RefGV) {
                            Modified |= assignSectionToGlobal(RefGV, Pass);
                          });
      }
    }
  }

  LLVM_DEBUG(dbgs() << "[gate-placement][stage] [END] Section Assignment Logic\n");
  return Modified;
}


std::string GatePlacementPass::getFunctionDomain(const std::string &FuncName) const {
  return getFunctionDomainInfo(FuncName).Domain;
}

GatePlacementPass::FunctionDomainInfo
GatePlacementPass::getFunctionDomainInfo(const std::string &FuncName) const {
  if (!Policy)
    return FunctionDomainInfo();
  return Policy->getFunctionDomainInfo(FuncName);
}

std::string GatePlacementPass::getObjectDomain(const std::string &ObjectName) const {
  if (!Policy)
    return "DefaultObjectDomain";
  return Policy->getObjectDomain(ObjectName);
}

bool GatePlacementPass::assignSectionToGlobal(GlobalValue &GV,
                                              GatePlacementPass *Pass) {
  if (GV.isDeclaration())
    return false;

  auto *GO = dyn_cast<GlobalObject>(&GV);
  if (!GO)
    return false;

  const std::string Name = GV.getName().str();
  if (Name.empty())
    return false;

  if (isLLVMReservedGlobal(Name)) {
    LLVM_DEBUG(dbgs() << "[gate-placement] [skip-section] Reserved global: "
                      << Name << "\n");
    return false;
  }

  const std::string Domain = Pass->getObjectDomain(Name);
  if (Domain.empty() || Domain == "DefaultObjectDomain") {
    LLVM_DEBUG(dbgs() << "[gate-placement] [no OD] " << Name << "\n");
    return false;
  }

  const Module &M = *GV.getParent();
  const std::string ObjectSection =
      computeSectionForDomain(M, Domain, /*IsFunction=*/false, KDataSectionPrefix);

  if (auto ExistingSection = GO->getSection(); !ExistingSection.empty()) {
    Pass->recordSectionAssignment("preserve_object", Name, Domain,
                                  ExistingSection.str());
    Pass->Metrics.SkippedObjectSections++;
    LLVM_DEBUG(dbgs() << "[gate-placement] [preserve-object-section] " << Name
                      << " keeps existing section=" << ExistingSection << "\n");
    return false;
  }

  GO->setSection(ObjectSection);
  Pass->recordSectionAssignment("object", Name, Domain, ObjectSection);
  Pass->Metrics.AssignedObjectSections++;
  LLVM_DEBUG(dbgs() << "[gate-placement] [global-domain] " << Name << " -> "
                    << Domain << " section=" << ObjectSection << "\n");
  return true;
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
  File << Metrics.ModuleName << "," << std::time(nullptr) << "\n";
}

void GatePlacementPass::logMetrics() const {
  LLVM_DEBUG(dbgs() << "[gate-placement] module=" << Metrics.ModuleName
                    << " instr_before=" << Metrics.InstructionsBeforePass
                    << " instr_after=" << Metrics.InstructionsAfterPass << "\n");
}

void GatePlacementPass::resetSectionAssignments() {
  SectionAssignments.clear();
  SectionAssignmentKeys.clear();
}

void GatePlacementPass::recordSectionAssignment(std::string Kind,
                                                std::string Symbol,
                                                std::string Domain,
                                                std::string Section) const {
  const std::string Key = Kind + "|" + Symbol + "|" + Domain + "|" + Section;
  if (!SectionAssignmentKeys.insert(Key).second)
    return;

  SectionAssignments.push_back(
      SectionAssignmentEntry{std::move(Kind), std::move(Symbol),
                             std::move(Domain), std::move(Section)});
}

void GatePlacementPass::saveSectionAssignmentsToFile(
    const std::string &Filename) const {
  std::ofstream File(Filename, std::ios::app);
  if (!File.is_open())
    return;

  for (const auto &Entry : SectionAssignments) {
    File << Entry.Kind << "," << Entry.Symbol << "," << Entry.Domain << ","
         << Entry.Section << "\n";
  }
}

} // namespace llvm

