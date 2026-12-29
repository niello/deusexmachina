#pragma once
#include <Game/GameVarStorage.h>
#include <Data/Params.h>
#include <Data/Metadata.h>

// Condition object that can be described declaratively and evaluated in a provided context

namespace DEM::Events
{
	class CConnection;
}

namespace DEM::Game
{
using PCondition = std::unique_ptr<class ICondition>;
class CGameSession;

struct CConditionData
{
	CStrID        Type;   // Empty type means no condition, always evaluates to 'true'
	Data::PParams Params; // And, Or and Not keep child conditions here as CConditionData values, deserialized once
};

DEM_META_BEGIN(CConditionData)
	DEM_META_FLAGS(NoDiff)
	DEM_FIELD(Type)
	DEM_FIELD(Params)
DEM_META_END

DEM_META_EQUALITY(CConditionData)

struct CConditionContext
{
	const CConditionData&  Condition;
	CGameSession&          Session;
	const CGameVarStorage* pVars = nullptr;
};

bool EvaluateCondition(const CConditionData& Cond, CGameSession& Session, const CGameVarStorage* pVars);
std::string GetConditionText(const CConditionData& Cond, CGameSession& Session, const CGameVarStorage* pVars);
HEntity ResolveEntityID(const Data::PParams& Params, CStrID ParamID, const CGameVarStorage* pVars);

using FEventCallback = std::function<void(std::unique_ptr<CGameVarStorage>&)>;

class ICondition
{
public:

	virtual ~ICondition() = default;

	virtual bool Evaluate(const CConditionContext& Ctx) const = 0;
	virtual void GetText(std::string& Out, const CConditionContext& Ctx) const {}
	virtual bool SubscribeRelevantEvents(std::vector<Events::CConnection>& OutSubs, const CConditionContext& Ctx, const FEventCallback& Callback) const { return false; }
};

class CFalseCondition : public ICondition
{
public:

	inline static const auto Type = "False"_sid;

	virtual bool Evaluate(const CConditionContext& Ctx) const override { return false; }
	virtual void GetText(std::string& Out, const CConditionContext& Ctx) const { Out.append("[NEVER]"); }
	virtual bool SubscribeRelevantEvents(std::vector<Events::CConnection>& OutSubs, const CConditionContext& Ctx, const FEventCallback& Callback) const override { return true; }
};

class CCompositeCondition : public ICondition
{
public:

	virtual bool SubscribeRelevantEvents(std::vector<Events::CConnection>& OutSubs, const CConditionContext& Ctx, const FEventCallback& Callback) const override;
};

class CAndCondition : public CCompositeCondition
{
public:

	inline static const auto Type = "And"_sid;

	virtual bool Evaluate(const CConditionContext& Ctx) const override;
};

class COrCondition : public CCompositeCondition
{
public:

	inline static const auto Type = "Or"_sid;

	virtual bool Evaluate(const CConditionContext& Ctx) const override;
};

class CNotCondition : public CCompositeCondition
{
public:

	inline static const auto Type = "Not"_sid;

	virtual bool Evaluate(const CConditionContext& Ctx) const override;
};

class CVarCmpConstCondition : public ICondition
{
public:

	inline static const auto Type = "VarCmpConst"_sid;

	virtual bool Evaluate(const CConditionContext& Ctx) const override;
	virtual void GetText(std::string& Out, const CConditionContext& Ctx) const;
};

class CVarCmpVarCondition : public ICondition
{
public:

	inline static const auto Type = "VarCmpVar"_sid;

	virtual bool Evaluate(const CConditionContext& Ctx) const override;
};

class CLuaStringCondition : public ICondition
{
public:

	inline static const auto Type = "LuaString"_sid;

	virtual bool Evaluate(const CConditionContext& Ctx) const override;
};

}

namespace DEM::Serialization
{
template<typename T, typename Enable> struct ParamsFormat;

template<>
struct ParamsFormat<Game::CConditionData, void>
{
	static void Serialize(Data::CData& Output, const Game::CConditionData& Value);
	static void Deserialize(const Data::CData& Input, Game::CConditionData& Value);
};

}
