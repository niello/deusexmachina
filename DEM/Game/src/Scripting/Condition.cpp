#include "Condition.h"
#include <Scripting/LogicRegistry.h>
#include <Game/SessionVars.h>
#include <Game/GameSession.h>
#include <Scripting/ScriptFragmentCache.h>
#include <Core/Application.h>
#include <Data/SerializeToParams.h>

namespace DEM::Game
{

// Constants instead of _sid because Compare is instantiated for every pair of value types
static const CStrID sidOpLess = "<"_sid;
static const CStrID sidOpLessEq = "<="_sid;
static const CStrID sidOpGreater = ">"_sid;
static const CStrID sidOpGreaterEq = ">="_sid;
static const CStrID sidOpEq = "=="_sid;
static const CStrID sidOpNeq = "!="_sid;

template<typename T, typename U>
static inline bool Compare(const T& Left, CStrID Op, const U& Right)
{
	if constexpr (Meta::is_equality_comparable<T, U>)
	{
		if (Op == sidOpEq) return Left == Right;
		if (Op == sidOpNeq) return !(Left == Right);
	}
	else if constexpr (Meta::is_less_comparable<T, U> && Meta::is_less_comparable<U, T>)
	{
		if (Op == sidOpEq) return !(Left < Right || Right < Left);
		if (Op == sidOpNeq) return Left < Right || Right < Left;
	}

	if constexpr (Meta::is_less_comparable<T, U>)
	{
		if (Op == sidOpLess) return Left < Right;
		if (Op == sidOpGreaterEq) return !(Left < Right);
	}

	if constexpr (Meta::is_less_comparable<U, T>)
	{
		if (Op == sidOpLessEq) return !(Right < Left);
		if (Op == sidOpGreater) return Right < Left;
	}

	::Sys::Error("DEM::Game::Compare() > unknown operator '{}' or incompatible types"_format(Op));
	return false;
}
//---------------------------------------------------------------------

static inline bool CompareVarData(HVar Left, CStrID Op, const Data::CData& Right, const CGameVarStorage& Vars)
{
	bool Result = false;
	Vars.Visit(Left, [&Right, Op, &Result](auto&& LeftValue)
	{
		using THRDType = Data::THRDType<std::decay_t<decltype(LeftValue)>>;
		if constexpr (Data::IsValueType<THRDType>)
		{
			if (const THRDType* pRightValue = Right.As<THRDType>()) //???TODO: compare HRD null to monostate?!
			{
				if constexpr (std::is_same_v<THRDType, std::string>)
					Result = Compare(LeftValue, Op, std::string_view{ *pRightValue });
				else
					Result = Compare(LeftValue, Op, *pRightValue);
			}
			else if constexpr (Meta::IsNumber<std::decay_t<decltype(LeftValue)>>)
			{
				if (const int* pInt = Right.As<int>())
					Result = Compare(LeftValue, Op, *pInt);
				else if (const float* pFloat = Right.As<float>())
					Result = Compare(LeftValue, Op, *pFloat);
			}
		}
	});

	return Result;
}
//---------------------------------------------------------------------

static inline bool CompareVarVar(HVar Left, CStrID Op, HVar Right, const CGameVarStorage& LeftVars, const CGameVarStorage& RightVars)
{
	bool Result = false;
	LeftVars.Visit(Left, [&RightVars, Right, Op, &Result](auto&& LeftValue)
	{
		RightVars.Visit(Right, [&LeftValue, Op, &Result](auto&& RightValue)
		{
			using TLeft = std::decay_t<decltype(LeftValue)>;
			using TRight = std::decay_t<decltype(RightValue)>;
			if constexpr (std::is_same_v<TLeft, TRight> || (Meta::IsNumber<TLeft> && Meta::IsNumber<TRight>))
				Result = Compare(LeftValue, Op, RightValue);
		});
	});

	return Result;
}
//---------------------------------------------------------------------

static std::pair<const CGameVarStorage*, HVar> FindVar(CGameSession& Session, const CGameVarStorage* pVars, CStrID ID)
{
	if (pVars)
	{
		auto Handle = pVars->Find(ID);
		if (Handle) return { pVars, Handle };
	}

	if (const auto* pSessionVars = Session.FindFeature<CSessionVars>())
	{
		auto Handle = pSessionVars->Runtime.Find(ID);
		if (Handle) return { &pSessionVars->Runtime, Handle };

		Handle = pSessionVars->Persistent.Find(ID);
		if (Handle) return { &pSessionVars->Persistent, Handle };
	}

	return { nullptr, {} };
}
//---------------------------------------------------------------------

bool EvaluateCondition(const CConditionData& Cond, CGameSession& Session, const CGameVarStorage* pVars)
{
	if (!Cond.Type) return true;

	const auto* pLogic = Session.FindFeature<CLogicRegistry>();
	if (!pLogic) return true;

	if (auto* pCondition = pLogic->FindCondition(Cond.Type))
		return pCondition->Evaluate({ Cond, Session, pVars });

	::Sys::Error("Unsupported condition type: {}"_format(Cond.Type));
	return false;
}
//---------------------------------------------------------------------

std::string GetConditionText(const CConditionData& Cond, CGameSession& Session, const CGameVarStorage* pVars)
{
	std::string Result;

	if (Cond.Type)
		if (const auto* pLogic = Session.FindFeature<CLogicRegistry>())
			if (auto* pCondition = pLogic->FindCondition(Cond.Type))
				pCondition->GetText(Result, { Cond, Session, pVars });

	return Result;
}
//---------------------------------------------------------------------

HEntity ResolveEntityID(const Data::PParams& Params, CStrID ParamID, const CGameVarStorage* pVars)
{
	if (auto* pParam = Params->Find(ParamID))
	{
		if (pParam->IsA<int>())
		{
			// An entity ID is provided in an action parameter
			return HEntity{ static_cast<HEntity::TRawValue>(pParam->GetValue<int>()) };
		}
		else if (pVars && pParam->IsA<CStrID>())
		{
			// An entity ID is stored in a flow player variable storage and is referenced in action by var ID
			if (auto Handle = pVars->Find(pParam->GetValue<CStrID>()))
			{
				HEntity Value;
				if (pVars->TryGet<HEntity>(Handle, Value)) return Value;

				const int Raw = pVars->Get<int>(Handle, static_cast<int>(HEntity{}.Raw));
				return HEntity{ static_cast<HEntity::TRawValue>(Raw) };
			}
		}
	}

	return {};
}
//---------------------------------------------------------------------

bool CCompositeCondition::SubscribeRelevantEvents(std::vector<Events::CConnection>& OutSubs, const CConditionContext& Ctx, const FEventCallback& Callback) const
{
	const auto& Params = Ctx.Condition.Params;
	if (!Params) return true;

	const auto* pLogic = Ctx.Session.FindFeature<CLogicRegistry>();
	if (!pLogic) return false;

	bool AllChangesCovered = true;
	for (const auto& Param : *Params)
	{
		const auto& Child = Param.GetRawValue().GetValue<CConditionData>();
		if (!Child.Type) continue;

		const auto* pCondition = pLogic->FindCondition(Child.Type);
		if (!pCondition || !pCondition->SubscribeRelevantEvents(OutSubs, { Child, Ctx.Session, Ctx.pVars }, Callback))
			AllChangesCovered = false;
	}
	return AllChangesCovered;
}
//---------------------------------------------------------------------

bool CAndCondition::Evaluate(const CConditionContext& Ctx) const
{
	const auto& Params = Ctx.Condition.Params;
	if (!Params) return true;

	for (const auto& Param : *Params)
		if (!EvaluateCondition(Param.GetRawValue().GetValue<CConditionData>(), Ctx.Session, Ctx.pVars)) return false;
	return true;
}
//---------------------------------------------------------------------

bool COrCondition::Evaluate(const CConditionContext& Ctx) const
{
	const auto& Params = Ctx.Condition.Params;
	if (!Params) return true;

	for (const auto& Param : *Params)
		if (EvaluateCondition(Param.GetRawValue().GetValue<CConditionData>(), Ctx.Session, Ctx.pVars)) return true;
	return false;
}
//---------------------------------------------------------------------

bool CNotCondition::Evaluate(const CConditionContext& Ctx) const
{
	const auto& Params = Ctx.Condition.Params;
	if (!Params) return true;

	return !EvaluateCondition(Params->begin()->GetRawValue().GetValue<CConditionData>(), Ctx.Session, Ctx.pVars);
}
//---------------------------------------------------------------------

bool CVarCmpConstCondition::Evaluate(const CConditionContext& Ctx) const
{
	const auto& Params = Ctx.Condition.Params;
	if (!Params) return true;

	const auto [pLeftVars, Left] = FindVar(Ctx.Session, Ctx.pVars, Params->Get<CStrID>("Left"_sid));
	if (!Left) return false;

	const auto* pRightParam = Params->Find("Right"_sid);
	return pRightParam && CompareVarData(Left, Params->Get<CStrID>("Op"_sid), pRightParam->GetRawValue(), *pLeftVars);
}
//---------------------------------------------------------------------

void CVarCmpConstCondition::GetText(std::string& Out, const CConditionContext& Ctx) const
{
	const auto& Params = Ctx.Condition.Params;
	if (!Params) return;

	Out.append(Params->Get<CStrID>("Left"_sid).ToStringView());
	Out.append(Params->Get<CStrID>("Op"_sid).ToStringView());
	if (const auto* pRightParam = Params->Find("Right"_sid))
		Out.append(Data::ToString(pRightParam->GetRawValue()));
	else
		Out.append("<MISSING>");
}
//---------------------------------------------------------------------

bool CVarCmpVarCondition::Evaluate(const CConditionContext& Ctx) const
{
	const auto& Params = Ctx.Condition.Params;
	if (!Params) return true;

	const auto [pLeftVars, Left] = FindVar(Ctx.Session, Ctx.pVars, Params->Get<CStrID>("Left"_sid));
	if (!Left) return false;

	const auto [pRightVars, Right] = FindVar(Ctx.Session, Ctx.pVars, Params->Get<CStrID>("Right"_sid));
	return Right && CompareVarVar(Left, Params->Get<CStrID>("Op"_sid), Right, *pLeftVars, *pRightVars);
}
//---------------------------------------------------------------------

bool CLuaStringCondition::Evaluate(const CConditionContext& Ctx) const
{
	const auto& Params = Ctx.Condition.Params;
	if (!Params) return true;

	const auto Code = Scripting::GetLuaCode(Params->FindValue("Code"_sid));
	if (!Code) return true;

	return Scripting::LuaCall<bool>(Ctx.Session.GetApp().ScriptFragments().Get(Code, "Vars"_sid), Ctx.pVars);
}
//---------------------------------------------------------------------

}

namespace DEM::Serialization
{

static bool IsComposite(CStrID Type)
{
	return Type == Game::CAndCondition::Type || Type == Game::COrCondition::Type || Type == Game::CNotCondition::Type;
}
//---------------------------------------------------------------------

// Not has its single child in the same form as And and Or, but in HRD the child is Params itself
void ParamsFormat<Game::CConditionData, void>::Serialize(Data::CData& Output, const Game::CConditionData& Value)
{
	Data::PParams Out(n_new(Data::CParams(2)));
	Out->Set("Type"_sid, Value.Type);

	if (!Value.Params || !IsComposite(Value.Type))
	{
		Out->Set("Params"_sid, Value.Params);
	}
	else if (Value.Type == Game::CNotCondition::Type)
	{
		Data::CData Child;
		Serialize(Child, Value.Params->begin()->GetRawValue().GetValue<Game::CConditionData>());
		Out->Set("Params"_sid, std::move(Child));
	}
	else
	{
		Data::PParams Children(n_new(Data::CParams(Value.Params->GetCount())));
		for (const auto& Param : *Value.Params)
		{
			Data::CData Child;
			Serialize(Child, Param.GetRawValue().GetValue<Game::CConditionData>());
			Children->Set(Param.GetName(), std::move(Child));
		}
		Out->Set("Params"_sid, std::move(Children));
	}

	Output = std::move(Out);
}
//---------------------------------------------------------------------

void ParamsFormat<Game::CConditionData, void>::Deserialize(const Data::CData& Input, Game::CConditionData& Value)
{
	const auto* pInput = Input.As<Data::PParams>();
	if (!pInput) return;

	if (const auto* pType = (*pInput)->Find("Type"_sid))
		DEM::ParamsFormat::Deserialize(pType->GetRawValue(), Value.Type);

	const auto* pParams = (*pInput)->Find("Params"_sid);
	if (!pParams) return;

	const auto& ParamsData = pParams->GetRawValue();
	DEM::ParamsFormat::Deserialize(ParamsData, Value.Params);
	if (!Value.Params || !IsComposite(Value.Type)) return;

	Data::PParams Children;
	if (Value.Type == Game::CNotCondition::Type)
	{
		Game::CConditionData Child;
		Deserialize(ParamsData, Child);
		Children = n_new(Data::CParams(1));
		Children->Set(Value.Type, std::move(Child));
	}
	else
	{
		Children = n_new(Data::CParams(Value.Params->GetCount()));
		for (const auto& Param : *Value.Params)
		{
			Game::CConditionData Child;
			Deserialize(Param.GetRawValue(), Child);
			Children->Set(Param.GetName(), std::move(Child));
		}
	}
	Value.Params = std::move(Children);
}
//---------------------------------------------------------------------

}
