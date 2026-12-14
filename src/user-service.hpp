/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2020 NKI/AVL, Netherlands Cancer Institute
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this
 *    list of conditions and the following disclaimer
 * 2. Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR
 * ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#pragma once

#include "types.hpp"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <optional>
#include <pqxx/pqxx>
#include <stop_token>
#include <string>
#include <utility>

// import zeem;
#include <zeem/zeem.hpp>
// import zeep;
#include <zeep/http/server.hpp>
#include <zeep/zeep.hpp>

// --------------------------------------------------------------------

struct User
{
	uint64_t id{};
	std::string name;
	std::string institution;
	std::string email;
	std::string password;
	std::chrono::time_point<std::chrono::system_clock> created;

	std::optional<std::chrono::time_point<std::chrono::system_clock>> lastLogin;

	std::optional<RunStatus> lastJobStatus;
	std::optional<std::chrono::time_point<std::chrono::system_clock>> lastJobDate;
	std::optional<int> lastJobNr;

	User(std::string name, std::string institution, std::string email, std::string password)
		: name(std::move(name))
		, institution(std::move(institution))
		, email(std::move(email))
		, password(std::move(password))
	{
	}

	User(const User &) = default;
	User(const pqxx::row &row); // NOLINT(hicpp-explicit-conversions)

	template <typename Archive>
	void serialize(Archive &ar, uint64_t /*version*/)
	{
		// clang-format off
		ar & zeem::name_value_pair("id", id)
		   & zeem::name_value_pair("name", name)
		   & zeem::name_value_pair("institution", institution)
		   & zeem::name_value_pair("email", email)
		   & zeem::name_value_pair("password", password)
		   & zeem::name_value_pair("created", created)
		   & zeem::name_value_pair("last-login", lastLogin)
		   & zeem::name_value_pair("last-job-nr", lastJobNr)
		   & zeem::name_value_pair("last-job-date", lastJobDate)
		   & zeem::name_value_pair("last-job-status", lastJobStatus);
		// clang-format on
	}

	[[nodiscard]] bool shouldRenewPassword() const;
};

// --------------------------------------------------------------------

class PasswordEncoder : public zeep::http::password_encoder
{
  public:
	static constexpr const char *name() { return ""; };

	[[nodiscard]] std::string encode(const std::string &password) const override;
	[[nodiscard]] bool matches(const std::string &raw_password, const std::string &stored_password) const override;
};

// --------------------------------------------------------------------

class UserService : public zeep::http::user_service
{
  public:
	UserService(const UserService &) = delete;
	UserService &operator=(const UserService &) = delete;

	~UserService();

	static void init(const std::string &admins);
	static UserService &instance();

	/// Validate the authorization, returns the validated user. Throws unauthorized_exception in case of failure
	[[nodiscard]] std::optional<zeep::http::user_details> load_user(const std::string &username) const override;
	[[nodiscard]] std::optional<zeep::http::user_details> load_user_by_id_token(
		const zeep::el::object &id_token_claims, const std::string &issuer) const override;
	[[nodiscard]] bool user_is_valid(const std::string &username) const override;

	[[nodiscard]] std::optional<zeep::http::user_details> getUserForEmailAddress(const std::string &email) const;

	// create a new user
	uint32_t createUser(const User &user);

	void updateUser(const User &user);

	void deleteUser(uint64_t id);
	void deleteUser(const User &user)
	{
		deleteUser(user.id);
	}

	void postResetPassword(const User &user);

	[[nodiscard]] User getUser(uint64_t id) const;
	[[nodiscard]] User getUser(const std::string &name) const;
	[[nodiscard]] User getUserForPasswordRequestToken(const std::string &token, const std::string &username);

	[[nodiscard]] std::vector<User> getAllUsers() const;

	uint32_t createRunID(const std::string &username);

	struct UserValidation
	{
		bool validName, validEmail, validInstitution, validPassword;

		explicit operator bool() { return validName and validEmail and validInstitution and validPassword; }
	};

	[[nodiscard]] UserValidation isValidUser(const User &user) const;
	[[nodiscard]] UserValidation isValidNewUser(const User &user) const;

	bool isValidEmailForUser(const User &user, const std::string &email);

	void coupleOpenID(const std::string &username, const std::string &iss, const std::string &sub);

  private:
	explicit UserService(const std::string &admins);

	void resetPWThread(std::stop_token stop_token);

	// To reset a password
	// void sendNewPassword(const std::string &username, const std::string &email);
	void resetPassword(const User &user);

	// List of valid reset password requests
	struct ResetRequestEntry
	{
		std::chrono::system_clock::time_point valid_until;
		std::string name;
		std::string secret;
	};

	std::mutex m_reset_mutex;
	std::vector<ResetRequestEntry> m_reset_requests;
	std::deque<std::unique_ptr<User>> m_reset_pw_queue;
	std::condition_variable_any m_reset_pw_available;
	std::jthread m_reset_pw_thread;

	static std::unique_ptr<UserService> s_instance;
	std::vector<std::string> m_admins;
};

// --------------------------------------------------------------------

class UserHTMLController : public zeep::http::login_controller
{
  public:
	UserHTMLController();

	[[nodiscard]] zeem::document load_login_form(const zeep::http::request &req) const override;

	zeep::http::reply get_register(const zeep::http::scope &scope,
		std::optional<std::string> iss, std::optional<std::string> sub, std::optional<std::string> email);

	zeep::http::reply post_register(const zeep::http::scope &scope, const std::string &username, const std::string &institution,
		const std::string &email, const std::string &password, const std::string &password2, const std::optional<std::string> &accept_gdpr,
		std::optional<std::string> iss, std::optional<std::string> sub);

	zeep::http::reply get_is_valid_password(const zeep::http::scope &scope, const std::string &password);

	zeep::http::reply get_reset_pw(const zeep::http::scope &scope, std::optional<std::string> token, std::optional<std::string> user);
	zeep::http::reply post_reset_pw(const zeep::http::scope &scope, const std::string &username, std::string email);
	zeep::http::reply post_reset_change_pw(const zeep::http::scope &scope, const std::string &token,
		const std::string &username, const std::string &newPassword, const std::string &newPassword2);

	zeep::http::reply get_change_pw(const zeep::http::scope &scope);
	zeep::http::reply post_change_pw(const zeep::http::scope &scope, const std::string &oldPassword,
		const std::string &newPassword, const std::string &newPassword2);

	zeep::http::reply get_update_info(const zeep::http::scope &scope);
	zeep::http::reply post_update_info(const zeep::http::scope &scope, const std::string &institution, const std::string &email);

	zeep::http::reply get_delete(const zeep::http::scope &scope);
	zeep::http::reply post_delete(const zeep::http::scope &scope);

	zeep::http::reply get_token_for_ccp4(const zeep::http::scope &scope, const std::string &reqid, const std::string &cburl);

	zeep::http::reply getTokens(const zeep::http::scope &scope);
	zeep::http::reply createToken(const zeep::http::scope &scope, std::string name);
	zeep::http::reply deleteToken(const zeep::http::scope &scope, uint64_t id);

	zeep::http::reply requestToken(const zeep::http::scope &scope, std::string name);
};

// --------------------------------------------------------------------
// Support for lifescience RI login using OpenID Connect

class OpenIDConnectController : public zeep::http::openid_controller
{
  public:
	OpenIDConnectController(const std::string &prefix_path,
		zeep::uri issuer, std::string client_id, std::string client_secret,
		zeep::http::openid_client_auth_method_type auth_method,
		zeep::uri redirect_uri);

	void set_server(zeep::http::basic_server *server) override;

	zeep::http::reply handle_unknown_user(const zeep::http::scope &scope, const zeep::el::object &id_token_claims) override;

	zeep::http::reply handle_get_couple(const zeep::http::scope &scope, const std::string &iss,
		const std::string &sub, const std::string &username);

	zeep::http::reply handle_post_couple(const zeep::http::scope &scope, const std::string &iss,
		const std::string &sub, const std::string &username, const std::string &password);
};
