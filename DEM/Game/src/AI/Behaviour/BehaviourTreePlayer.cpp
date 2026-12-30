#include "BehaviourTreePlayer.h"
#include <AI/Behaviour/BehaviourTreeAsset.h>
#include <AI/Behaviour/BehaviourTreeComponent.h>
#include <AI/AIStateComponent.h>
#include <AI/CommandStackComponent.h>
#include <Game/ECS/GameWorld.h>
#include <Game/GameSession.h>
#include <Events/Connection.h> // for destruction
#include <Math/Math.h>

namespace DEM::AI
{
constexpr auto BT_PLAYER_MIN_BUFFER_ALIGNMENT = sizeof(void*);
static_assert(__STDCPP_DEFAULT_NEW_ALIGNMENT__ >= BT_PLAYER_MIN_BUFFER_ALIGNMENT);

template<typename T>
static inline size_t CalcStackSize(const CBehaviourTreeAsset& Asset)
{
	return Math::CeilToMultiple(Asset.GetMaxDepth() * sizeof(T), BT_PLAYER_MIN_BUFFER_ALIGNMENT);
}
//---------------------------------------------------------------------

static inline size_t CalcBlackboardVarsSize(const CBehaviourTreeAsset& Asset)
{
	return Math::CeilToMultiple(Asset.GetBlackboardKeys().size() * sizeof(HVar), BT_PLAYER_MIN_BUFFER_ALIGNMENT);
}
//---------------------------------------------------------------------

static inline size_t CalcBufferSize(const CBehaviourTreeAsset& Asset)
{
	const auto TraversalStackBytes = CalcStackSize<U16>(Asset);
	const auto InstanceDataPtrStackBytes = CalcStackSize<CBehaviourTreePlayer::CDataStackRecord>(Asset);
	const auto BBVarsBytes = CalcBlackboardVarsSize(Asset);
	return 3 * TraversalStackBytes + InstanceDataPtrStackBytes + BBVarsBytes + Asset.GetMaxInstanceBytes();
}
//---------------------------------------------------------------------

CBehaviourTreePlayer::CBehaviourTreePlayer() = default;

// FIXME: default moving leaves _pSession and _ActiveDepth in the source, so Stop() in its destructor may crash without an asset!
CBehaviourTreePlayer::CBehaviourTreePlayer(CBehaviourTreePlayer&&) noexcept = default;
CBehaviourTreePlayer& CBehaviourTreePlayer::operator =(CBehaviourTreePlayer&& Other) noexcept = default;
//---------------------------------------------------------------------

CBehaviourTreePlayer::~CBehaviourTreePlayer()
{
	Stop();
}
//---------------------------------------------------------------------

void CBehaviourTreePlayer::SetAsset(PBehaviourTreeAsset Asset)
{
	const auto PrevBytes = _Asset ? CalcBufferSize(*_Asset) : 0;

	Stop();

	_Asset = std::move(Asset);
	if (!_Asset) return;

	// Allocate a single buffer for traversal stacks and node instance data
	const auto NewBytes = CalcBufferSize(*_Asset);
	if (PrevBytes < NewBytes)
	{
		_MemBuffer.reset(new std::byte[NewBytes]);
		n_assert_dbg(Math::IsAligned<BT_PLAYER_MIN_BUFFER_ALIGNMENT>(_MemBuffer.get()));
	}

	static_assert(std::is_trivial_v<U16>, "U16 must be a trivial type to skip explicit construction!"); // just in case
	static_assert(std::is_trivial_v<CDataStackRecord>, "CDataStackRecord must be a trivial type to skip explicit construction!");

	const auto TraversalStackBytes = CalcStackSize<U16>(*_Asset);
	const auto InstanceDataPtrStackBytes = CalcStackSize<CDataStackRecord>(*_Asset);
	const auto BBVarsBytes = CalcBlackboardVarsSize(*_Asset);

	auto* pRawMem = _MemBuffer.get();

	_pNewStack = reinterpret_cast<U16*>(pRawMem);
	pRawMem += TraversalStackBytes;

	_pRequestStack = reinterpret_cast<U16*>(pRawMem);
	pRawMem += TraversalStackBytes;

	_pActiveStack = reinterpret_cast<U16*>(pRawMem);
	pRawMem += TraversalStackBytes;

	_pNodeInstanceData = reinterpret_cast<CDataStackRecord*>(pRawMem);
	pRawMem += InstanceDataPtrStackBytes;

	_pBBVars = reinterpret_cast<HVar*>(pRawMem);
	pRawMem += BBVarsBytes;

	_pInstanceDataBuffer = pRawMem;
}
//---------------------------------------------------------------------

bool CBehaviourTreePlayer::Start(Game::CGameSession& Session, Game::HEntity ActorID)
{
	if (!_Asset || !ActorID) return false;

	auto* pWorld = Session.FindFeature<Game::CGameWorld>();
	if (!pWorld) return false;

	auto* pBrain = pWorld->FindComponent<CAIStateComponent>(ActorID);
	if (!pBrain) return false;

	_pSession = &Session;
	_ActorID = ActorID;

	// Variables that are not set yet are added without a value
	std::ranges::transform(_Asset->GetBlackboardKeys(), _pBBVars, [pBrain](CStrID Key) { return pBrain->Blackboard.FindOrAdd(Key); });

	for (U16 i = 0; i < _Asset->GetNodeCount(); ++i)
		_Asset->GetNode(i)->pNodeImpl->OnTreeStarted(i, *this);

	// All blackboard changes are handled by a single subscription. It is both optimal
	// and deals with the lack of knowledge about a blackboard in a condition system.
	if (!_BBKeyToNode.empty())
	{
		// The player moves in memory when the component storage grows, so it must be found by entity ID
		_NodeSubs.push_back(pBrain->Blackboard.OnChanged.Subscribe([pWorld, ActorID](HVar BBVar)
		{
			auto* pComponent = pWorld->FindComponent<CBehaviourTreeComponent>(ActorID);
			if (!pComponent) return;

			// Empty BBVar means that all variables are affected, e.g. the blackboard was cleared
			auto& Player = pComponent->Player;
			for (const auto [BBKeyIndex, NodeIndex] : Player._BBKeyToNode)
				if (!BBVar || BBVar == Player._pBBVars[BBKeyIndex])
					Player.RequestEvaluation(NodeIndex);
		}));
	}

	return true;
}
//---------------------------------------------------------------------

void CBehaviourTreePlayer::Stop()
{
	// Is not playing without a session
	if (!_pSession) return;

	// Deactivate an active subtree even if there are missing components
	auto* pWorld = _pSession->FindFeature<Game::CGameWorld>();
	auto* pBrain = pWorld ? pWorld->FindComponent<CAIStateComponent>(_ActorID) : nullptr;
	auto* pActuator = pWorld ? pWorld->FindComponent<CCommandStackComponent>(_ActorID) : nullptr;
	ResetActivePath(CBehaviourTreeContext{ *_pSession, _ActorID, pBrain, pActuator, _pBBVars });

	_BBKeyToNode.clear();
	_NodeSubs.clear();
	_pSession = nullptr;
	_ActorID = {};
}
//---------------------------------------------------------------------

//???instead rewrite to Push/PopActiveNode? Then level will come from _ActiveDepth!
EBTStatus CBehaviourTreePlayer::ActivateNode(U16 Index, CDataStackRecord& InstanceDataRecord, const CBehaviourTreeContext& Ctx)
{
	auto* pNode = _Asset->GetNode(Index);
	n_assert_dbg(pNode);
	if (!pNode) return EBTStatus::Failed;

	auto* pNodeImpl = pNode->pNodeImpl;

	// Allocate bytes for node instance data
	InstanceDataRecord.pPrevStackTop = _pInstanceDataBuffer;
	if (const auto DataSize = pNodeImpl->GetInstanceDataSize())
	{
		//???FIXME: must also consider MinInstanceAlignment from asset loading? or now it is guaranteed to work correctly?
		InstanceDataRecord.pNodeData = Math::NextAligned(_pInstanceDataBuffer, pNodeImpl->GetInstanceDataAlignment());
		_pInstanceDataBuffer = InstanceDataRecord.pNodeData + DataSize;
	}
	else
	{
		InstanceDataRecord.pNodeData = nullptr;
	}

	const auto Status = pNodeImpl->Activate(InstanceDataRecord.pNodeData, Ctx);

	// On failure cancel effects of possible partial activation and free allocated bytes
	if (Status == EBTStatus::Failed)
		DeactivateNode(Index, InstanceDataRecord, Ctx);

	return Status;
}
//---------------------------------------------------------------------

void CBehaviourTreePlayer::DeactivateNode(U16 Index, CDataStackRecord& InstanceDataRecord, const CBehaviourTreeContext& Ctx)
{
	_Asset->GetNode(Index)->pNodeImpl->Deactivate(InstanceDataRecord.pNodeData, Ctx);

	// Free bytes allocated for this instance
	_pInstanceDataBuffer = InstanceDataRecord.pPrevStackTop;
}
//---------------------------------------------------------------------

void CBehaviourTreePlayer::ResetActivePath(const CBehaviourTreeContext& Ctx)
{
	while (_ActiveDepth)
	{
		--_ActiveDepth;
		DeactivateNode(_pActiveStack[_ActiveDepth], _pNodeInstanceData[_ActiveDepth], Ctx);
	}
}
//---------------------------------------------------------------------

EBTStatus CBehaviourTreePlayer::Update(float dt)
{
	ZoneScoped;

	if (!_Asset || !_pSession || !_ActorID) return EBTStatus::Failed;

	auto* pWorld = _pSession->FindFeature<Game::CGameWorld>();
	if (!pWorld) return EBTStatus::Failed;

	auto* pBrain = pWorld->FindComponent<CAIStateComponent>(_ActorID);
	if (!pBrain) return EBTStatus::Failed;

	auto* pActuator = pWorld->FindComponent<CCommandStackComponent>(_ActorID);
	if (!pActuator) return EBTStatus::Failed;

	// Proceed to update only when we have all necessary components
	CBehaviourTreeContext Ctx{ *_pSession, _ActorID, pBrain, pActuator, _pBBVars };

	// Start from the root
	_pNewStack[0] = 0;
	EBTStatus Status = EBTStatus::Running;
	U16 PrevIdx = 0;
	U16 NextIdx = 0;
	U16 CurrIdx = 0;
	U16 NewLevel = 0;

	while (true)
	{
		const bool IsGoingDown = (CurrIdx >= PrevIdx);
		const auto* pNode = _Asset->GetNode(CurrIdx);

		// If traversing down and following the active path
		if (IsGoingDown && NewLevel < _ActiveDepth && CurrIdx == _pActiveStack[NewLevel])
		{
			// Update an already active node
			std::tie(Status, NextIdx) = pNode->pNodeImpl->Update(CurrIdx, _pNodeInstanceData[NewLevel].pNodeData, dt, Ctx);

			// The most often case for the node is to request itself when explicit traversal change is not needed
			if (NextIdx == CurrIdx)
			{
				// If no children, return to parent. Else proceed to the active child node or overriding high priority request.
				const auto NextLevel = NewLevel + 1;
				NextIdx = (NextLevel == _ActiveDepth) ? pNode->SkipSubtreeIndex : _pRequestStack[NextLevel];
			}
		}
		else
		{
			// Search for a new active path in the tree.
			// NB: Status value makes sense only for upwards traversal, otherwise the node is considered Running.
			if (IsGoingDown)
				std::tie(Status, NextIdx) = pNode->pNodeImpl->TraverseFromParent(CurrIdx, pNode->SkipSubtreeIndex, Ctx);
			else
				std::tie(Status, NextIdx) = pNode->pNodeImpl->TraverseFromChild(CurrIdx, pNode->SkipSubtreeIndex, NextIdx, Status, Ctx);

			// If the node requests itself, it is the new active node
			if (NextIdx == CurrIdx)
			{
				// When we have no active subtree we will activate nodes starting from the root
				U16 Level = 0;

				// Deactivate the previously active subtree up to common parent with the new one.
				// NB: both stacks always start from the root so [0] is always identical and Level won't become negative.
				if (_ActiveDepth)
				{
					Level = _ActiveDepth - 1;
					while (Level > NewLevel || _pActiveStack[Level] != _pNewStack[Level])
					{
						DeactivateNode(_pActiveStack[Level], _pNodeInstanceData[Level], Ctx);
						--Level;
					}

					// Proceed from the common parent to the first child on the new path (if any)
					++Level;
				}

				// Activate the new subtree
				while (Level <= NewLevel)
				{
					const auto ActivatingIdx = _pNewStack[Level];
					Status = ActivateNode(ActivatingIdx, _pNodeInstanceData[Level], Ctx);

					n_assert_dbg(static_cast<size_t>(std::distance(_pNodeInstanceData[0].pPrevStackTop, _pInstanceDataBuffer)) <= _Asset->GetMaxInstanceBytes());

					// NB: difference between Succeeded and Running is important for the deepest active action as it is passed to parents
					if (Status == EBTStatus::Failed)
					{
						// Rollback to the last successfully activated node and stop activation
						NewLevel = Level - 1;
						pNode = _Asset->GetNode(_pActiveStack[NewLevel]);
						break;
					}

					_pActiveStack[Level++] = ActivatingIdx;
				}

				// "Level" is now 1 level past the last activated node
				_ActiveDepth = Level;

				// A new subtree was activated and the status must be returned to the active node's parent regardless of the value.
				// NB: the deepest active node can't currently proceed down the tree, it should have done that in Traverse. May change later.
				NextIdx = pNode->SkipSubtreeIndex;
			}
		}

		// Make sure that we either descend to one of children or return to the parent and not jump randomly
		n_assert_dbg(NextIdx > CurrIdx && NextIdx <= pNode->SkipSubtreeIndex);

		// Make sure that we don't return to one of previous children of the same parent, literally:
		// we either descended here (not returned from child at all) or that child goes before the one we are going to
		n_assert_dbg(IsGoingDown || PrevIdx < NextIdx);

		PrevIdx = CurrIdx;

		if (NextIdx >= pNode->SkipSubtreeIndex)
		{
			// Subtree is finished, must return to the parent
			if (!NewLevel) break;
			CurrIdx = _pNewStack[--NewLevel];
		}
		else
		{
			// Proceed to the child
			_pNewStack[++NewLevel] = NextIdx;
			CurrIdx = NextIdx;
		}
	}

	// Initially we have no higher priority requests and default to continuing along the current active path
	std::copy_n(_pActiveStack, _ActiveDepth, _pRequestStack);

	// If the tree is not running, the current active path is no longer active and must be deactivated
	if (Status != EBTStatus::Running) ResetActivePath(Ctx);

	return Status;
}
//---------------------------------------------------------------------

bool CBehaviourTreePlayer::RequestEvaluation(U16 Index)
{
	// Nothing to override, evaluation will start from the root
	if (!_ActiveDepth) return false;

	// Only higher priority nodes can override the active path
	const U16 ActiveLevel = _ActiveDepth - 1;
	if (_pActiveStack[ActiveLevel] <= Index) return false;

	// Bubble request up to the common parent on the active path (the root in the worst case) and stop below it
	U16 CandidateIdx = Index;
	U16 CurrIdx = Index;
	const auto* pNode = _Asset->GetNode(CurrIdx);
	while (ActiveLevel < pNode->DepthLevel || CurrIdx < _pActiveStack[pNode->DepthLevel])
	{
		if (!pNode->pNodeImpl->CanOverrideLowerPriorityNodes()) return false;

		CandidateIdx = CurrIdx;
		CurrIdx = pNode->ParentIndex;
		pNode = _Asset->GetNode(CurrIdx);
	}

	// CandidateIdx is the first divergence point between the request path and the active path
	const auto CandidateLevel = _Asset->GetNode(CandidateIdx)->DepthLevel;
	auto& RequestSlot = _pRequestStack[CandidateLevel];

	// A sibling with higher priority already requested evaluation
	if (CandidateIdx >= RequestSlot) return false;

	// Finally register a request
	RequestSlot = CandidateIdx;
	return true;
}
//---------------------------------------------------------------------

}
