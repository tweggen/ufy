/**
 * @file module.cpp
 *
 * The registry, and the defaults a module or panel need not write.
 */

#include "module.hpp"

#include <algorithm>
#include <cstring>

namespace lens {

const PanelKind PanelKind::Placeholder{ "placeholder" };
const PanelKind PanelKind::Help{ "help" };
const PanelKind PanelKind::Palette{ "palette" };
const PanelKind PanelKind::Transcript{ "transcript" };
const PanelKind PanelKind::Solutions{ "solutions" };
const PanelKind PanelKind::Inspector{ "inspector" };
const PanelKind PanelKind::Diagnostics{ "diagnostics" };
const PanelKind PanelKind::Source{ "source" };
const PanelKind PanelKind::Catalogue{ "catalogue" };
const PanelKind PanelKind::Image{ "image" };
const PanelKind PanelKind::Confirm{ "confirm" };
const PanelKind PanelKind::Trace{ "trace" };

bool PanelKind::operator == ( const PanelKind& o ) const
{
    return m_id == o.m_id || std::strcmp( m_id, o.m_id ) == 0;
}


// -- defaults ----------------------------------------------------------------

bool Panel::complete( Model&, Buffer& ) const { return false; }

bool Panel::hasLocalMenu() const { return false; }

LocalMenu Panel::localMenu( const Model&, const Rect& ) const { return LocalMenu(); }

void Panel::followCursor( Model&, Buffer&, const Rect& ) const {}

bool Panel::observeScroll( const Model&, const Buffer&, const Rect&, ScrollView& ) const
{
    return false;
}

void Module::registerCommands( CommandTable& ) const {}
void Module::bindKeys( Keymap& ) const {}
std::vector<HelpTopic> Module::helpTopics() const { return {}; }
std::vector<const Panel*> Module::panels() const { return {}; }
void Module::onSessionEvent( Model&, const us::Event& ) const {}
void Module::onLocalAnswer( Model&, const LocalAnswer& ) const {}
std::unique_ptr<ModuleState> Module::makeState() const { return nullptr; }


// -- the registry -------------------------------------------------------------

namespace {

/*
 * Function-local, so it exists before the first registrar runs: the
 * registrars are static objects in other translation units, and the order
 * those are initialised in is unspecified.
 */
std::vector<std::unique_ptr<Module>>& owned()
{
    static std::vector<std::unique_ptr<Module>> modules;
    return modules;
}

std::vector<const Module*>& sorted()
{
    static std::vector<const Module*> view;
    return view;
}

} // namespace


ModuleRegistrar::ModuleRegistrar( std::unique_ptr<Module> module )
{
    owned().push_back( std::move( module ) );

    std::vector<const Module*>& view = sorted();
    view.clear();
    for( const std::unique_ptr<Module>& m : owned() ) {
        view.push_back( m.get() );
    }
    /* By order, then id: link order must not decide what the menus say. */
    std::sort( view.begin(), view.end(), []( const Module* a, const Module* b ) {
        const ModuleInfo ia = a->info();
        const ModuleInfo ib = b->info();
        return ia.order != ib.order ? ia.order < ib.order : ia.id < ib.id;
    } );
}


const std::vector<const Module*>& modules()
{
    return sorted();
}


const Panel* panelFor( const PanelKind& kind )
{
    for( const Module* module : modules() ) {
        for( const Panel* panel : module->panels() ) {
            if( panel->kind() == kind ) {
                return panel;
            }
        }
    }
    return NULL;
}


// -- the model's side -----------------------------------------------------------

ModuleState* Model::moduleState( const std::string& moduleId )
{
    return const_cast<ModuleState*>(
        static_cast<const Model*>( this )->moduleState( moduleId ) );
}


const ModuleState* Model::moduleState( const std::string& moduleId ) const
{
    auto found = m_moduleStates.find( moduleId );
    if( found != m_moduleStates.end() ) {
        return found->second.get();
    }
    for( const Module* module : modules() ) {
        if( module->info().id == moduleId ) {
            std::unique_ptr<ModuleState> state = module->makeState();
            ModuleState* raw = state.get();
            if( raw ) {
                m_moduleStates[ moduleId ] = std::move( state );
            }
            return raw;
        }
    }
    return NULL;
}


void Model::foldLocal( const LocalAnswer& answer )
{
    for( const Module* module : modules() ) {
        if( module->info().id == answer.module ) {
            module->onLocalAnswer( *this, answer );
            return;
        }
    }
}


void installDefaults( Model& model )
{
    registerShellCommands( model );

    Keymap keymap = defaultKeymap();
    for( const Module* module : modules() ) {
        module->bindKeys( keymap );
    }
    /* What the help is written in; a profile or lens.toml may change the
     * rest from here on (Keymap::respell). */
    keymap.markStock();
    model.keymap() = keymap;

    /* After both, so the generated keymap page reflects real bindings. */
    model.rebuildHelp();
}

} // namespace lens
