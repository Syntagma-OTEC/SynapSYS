/**
 * @file Scope.h
 * @brief How long a page or an overlay is allowed to stay open.
 * @author SashexSRB
 */

#pragma once

namespace synapsys::ui {

    /**
     * @brief What a page or an overlay belongs to, which decides when it is closed for it.
     */
    enum class Scope {
        App,     ///< The application: stays open across logins, like a page of the login screen.
        Session  ///< One login: closed when it ends, since what it shows and sends is that server's.
    };

}
