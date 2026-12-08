// 层：数据
#pragma once
#include <paleo_data/interpretation.h>

// The manual editing rules come from the supplied 20261029 example's
// StratigraphyWidget. No rendering or persistence is performed here.
namespace paleo::stratigraphy_edit {
struct Group { std::string cycleId; int number=0, direction=0; };
void move(paleo::data::InterpretationDocument&, long long well, const std::string& id, double md);
void properties(paleo::data::InterpretationDocument&, long long well, const std::string& id,
                double md, const std::string& name, bool locked);
std::string add(paleo::data::InterpretationDocument&, long long well, double md, const std::string& name, const std::string& role = {});
void remove(paleo::data::InterpretationDocument&, long long well, const std::string& id);
std::string confirm(paleo::data::InterpretationDocument&, long long well, const std::string& id);
void cycle(paleo::data::InterpretationDocument&, long long well, const std::string& id,
           const std::string& name, int level, int direction);
void hierarchy(paleo::data::InterpretationDocument&, long long well, const std::string& segment,
               const std::vector<Group>& groups);

// stratigraphy-web/crosswell-links/v1 authoring. Manual authoring snaps to a
// boundary object when objectId is non-empty (it must exist in the well),
// otherwise the endpoint is a free depth — both forms are first-class in the
// durable model. New manual links are born confirmed: they are the user's
// explicit intent, not algorithm output awaiting review.
struct LinkEndpointSpec {
 long long wellId=0;
 std::string objectId;  // non-empty → boundaries object reference
 double depth=0.0;      // free depth when objectId is empty
};
// Returns the link id. Duplicate authoring (same endpoint objects or free
// depths within 1e-6 in the same wells) returns the existing manual link id
// instead of stacking duplicates.
std::string addManualLink(paleo::data::InterpretationDocument&, const LinkEndpointSpec& left,
                          const LinkEndpointSpec& right);
// Explicit user deletion removes the link object regardless of provenance;
// a later algorithm rerun may regenerate algorithm links, which is the
// documented reset semantics.
void removeLink(paleo::data::InterpretationDocument&, const std::string& linkId);
// Manual routing bend as a fraction of the section gap width (clamped to
// [-1, 1]); zero clears the bend. Provenance/status are unchanged.
void setLinkControlOffset(paleo::data::InterpretationDocument&, const std::string& linkId,
                          double offset);
// Promote an algorithm/review link to confirmed manual correlation link.
void confirmLink(paleo::data::InterpretationDocument&, const std::string& linkId);
}
