#pragma once
#include <Game/ECS/Entity.h>
#include <Data/Ptr.h>
#include <Data/StringID.h>

// Plays a CBehaviourTreeAsset and tracks its state. Parallel tasks can be implemented using their own nested players.

namespace DEM::Events
{
	class CConnection;
}

namespace DEM::Game
{
	class CGameSession;
}

struct HVar;

namespace DEM::AI
{
using PBehaviourTreeAsset = Ptr<class CBehaviourTreeAsset>;
enum class EBTStatus : U8;
struct CBehaviourTreeContext;

class CBehaviourTreePlayer final
{
public:

	struct CDataStackRecord
	{
		std::byte* pNodeData;
		std::byte* pPrevStackTop;
	};

private:

	PBehaviourTreeAsset              _Asset;
	Game::CGameSession*              _pSession = nullptr;
	Game::HEntity                    _ActorID;
	std::vector<Events::CConnection> _NodeSubs;
	std::vector<std::pair<U16, U16>> _BBKeyToNode; // Indices of BB keys and nodes that are affected by their change

	std::unique_ptr<std::byte[]>     _MemBuffer;
	HVar*                            _pBBVars = nullptr;             // Blackboard variables in the order of asset keys, found on start
	U16*                             _pNewStack = nullptr;           // Current traversal path
	U16*                             _pRequestStack = nullptr;       // Currently activated path overridden by requests from higher priority nodes
	U16*                             _pActiveStack = nullptr;        // Currently activated path
	CDataStackRecord*                _pNodeInstanceData = nullptr;   // Pointers to node instance data of active path nodes
	std::byte*                       _pInstanceDataBuffer = nullptr; // Top of the stack allocation buffer for node instance data

	U16                               _ActiveDepth = 0;               // Depth of _pActiveStack

	EBTStatus ActivateNode(U16 Index, CDataStackRecord& InstanceDataRecord, const CBehaviourTreeContext& Ctx);
	void      DeactivateNode(U16 Index, CDataStackRecord& InstanceDataRecord, const CBehaviourTreeContext& Ctx);
	void      ResetActivePath(const CBehaviourTreeContext& Ctx);

public:

	CBehaviourTreePlayer();
	CBehaviourTreePlayer(CBehaviourTreePlayer&&) noexcept;
	~CBehaviourTreePlayer();

	CBehaviourTreePlayer& operator =(CBehaviourTreePlayer&& Other) noexcept;

	void      SetAsset(PBehaviourTreeAsset Asset);
	bool      Start(Game::CGameSession& Session, Game::HEntity ActorID);
	void      Stop();
	EBTStatus Update(float dt);
	bool      RequestEvaluation(U16 Index);
	void      EvaluateOnBlackboardChange(U16 BBKeyIndex, U16 Index) { _BBKeyToNode.emplace_back(BBKeyIndex, Index); }

	CBehaviourTreeAsset* GetAsset() const { return _Asset.Get(); }
	Game::CGameSession*  GetSession() const { return _pSession; }
	Game::HEntity        GetActorID() const { return _ActorID; }
	auto&                Subscriptions() { return _NodeSubs; }
	bool                 IsPlaying() const { return !!_pSession; }
};

}
