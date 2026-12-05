// comic_core.h - pure, host-testable logic for the German Confederation vote.
// No Windows or engine types here: the DLL adapts engine data into these
// structures and the tests build them directly.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace comic {

// One member of the German Confederation as the engine sees it at the moment
// the window opens.
struct MemberState {
    std::string tag;             // country tag, e.g. "AUS"
    std::string name;            // localised display name
    bool greatPower = false;     // candidate eligibility
    std::string sphereLeaderTag; // empty when the country is not in a sphere
    bool isPlayer = false;
};

// A candidate for the Confederation leadership (a German Great Power).
// `tag` must also appear in VoteInput::members for its own vote.
struct Candidate {
    std::string tag;
    std::string name;
};

enum class VoteReason {
    Player,     // the human country voted
    Self,       // a candidate voted for itself
    Sphere,     // the member is in the candidate's sphere
    Relations,  // the member picked the best bilateral opinion
    Default,    // no preference: fell back to the default candidate
    Abstain     // no candidate available or no valid vote
};

struct MemberVote {
    std::string memberTag;
    std::string voteTag;   // empty on abstain
    VoteReason reason = VoteReason::Abstain;
    int score = 0;         // opinion score used, when applicable
};

struct VoteResult {
    std::vector<MemberVote> votes;
    std::string leaderTag;        // empty when no candidate exists
    int leaderVotes = 0;
    bool tie = false;
    bool provisional = false;     // the player has not voted yet
};

struct VoteInput {
    std::vector<MemberState> members;
    std::vector<Candidate> candidates;      // ordered; index 0 is the first tie-breaker
    std::string defaultCandidateTag;        // Austria when eligible
    std::string playerTag;
    std::string playerVoteTag;              // empty until the player votes
    // Bilateral opinion of `member` towards `candidate`, higher is better.
    // Missing pairs must return 0.
    std::function<int(const std::string& member, const std::string& candidate)> opinion;
};

// True when `tag` is one of the candidates.
bool IsCandidate(const std::vector<Candidate>& candidates, const std::string& tag);

// Resolve the default leader: the configured default when it is a candidate,
// otherwise the first candidate in the supplied order. Empty when there is no
// candidate at all.
std::string DefaultLeader(const std::vector<Candidate>& candidates,
                          const std::string& preferredTag);

// Compute one vote per member. Deterministic: equal inputs give equal outputs.
VoteResult ComputeVotes(const VoteInput& input);

} // namespace comic
